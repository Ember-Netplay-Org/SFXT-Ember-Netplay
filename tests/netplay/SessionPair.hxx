#pragma once

// Two RollbackSessions in one process, each over its own MockBattle, talking
// through an ImpairedLink: what two machines playing a match look like to the
// rollback core. Each side plays the scripted pads, ticking at kTickMs.
//
// GGPO's clocks are real (its handshake, its quality reports, its disconnect
// timer), so the pair runs in real time, but four times as fast as the game:
// a tick every 4 ms. The link's delays are real milliseconds, so a 25 ms link
// is about 6 frames away at that rate, which makes rollbacks frequent and
// keeps 3,000 frames to about 12 seconds.

#include "ImpairedLink.hxx"
#include "MockBattle.hxx"
#include "netplay/RollbackSession.hxx"

#include "test_support.hxx"

#include <chrono>
#include <cstdio>
#include <functional>
#include <string>
#include <thread>
#include <vector>

namespace sfxt::netplay::testbed {

constexpr std::chrono::milliseconds kTickMs{4};

// The pads side `side` holds on input frame `frame`: a choice from the moves
// the mock reads, held for 4 (P1) or 5 (P2) frames, so GGPO's guess (the last
// input again) is right most frames and wrong at every change. The prompt bits
// change every two seconds of frames: they must travel, and never reach the game.
inline SfxtInput ScriptedInput(int side, int frame)
{
	static constexpr std::uint16_t kMoves[] = {0, kForward, kBack, kForward | kPunch, kPunch, kUp, kBack | kPunch, kUp | kForward};
	const std::uint32_t segment = static_cast<std::uint32_t>(frame) / static_cast<std::uint32_t>(4 + side);
	const std::uint32_t mixed = segment * 2654435761u ^ static_cast<std::uint32_t>(side) * 0x9e3779b9u;
	SfxtInput input;
	input.pad[0] = kMoves[mixed >> 29];
	input.prompt = (frame / 120) % 2 ? 0x10u << side : 0;
	return input;
}

inline LogSink StderrLog(const char* who)
{
	return [who](std::string_view line) { std::fprintf(stderr, "[%s] %.*s\n", who, static_cast<int>(line.size()), line.data()); };
}

struct SessionPair {
	MockBattle games[2];
	RollbackSession sessions[2]{RollbackSession(games[0]), RollbackSession(games[1])};
	ImpairedLink link;
	// Every checkpoint each side published, taken as it is, as the verifier does.
	std::vector<Checkpoint> checkpoints[2];
	// Every frame as it was played on each side, read as they become final, as a replay's recorder reads them.
	std::vector<FrameRecord> inputs[2];
	// Prompt bits each side's runtime adds to its scripted input on an input frame (the rematch prompt's), none unset.
	std::function<std::uint32_t(int side, int frame)> promptBits;

	// `watchers`: P1 also streams to these (watcher_session_test.cxx).
	SessionPair(ImpairedLink::Shape shape, int delayP1, int delayP2, std::vector<WatcherStreams::Watcher> watchers = {},
		std::uint64_t watcherSyncDeadlineMs = sf4e::SpectatorPolicy::SyncDeadlineMs) : link(shape)
	{
		const int delays[2] = {delayP1, delayP2};
		for (int side = 0; side < 2; ++side) {
			FighterSeat seat;
			seat.player = side;
			seat.inputDelay = delays[side];
			seat.localPort = link.PeerPort(side);
			seat.peers[static_cast<std::size_t>(1 - side)] = {"127.0.0.1", link.RelayPort()};
			seat.watchers = watchers;
			seat.watcherSyncDeadlineMs = watcherSyncDeadlineMs;
			const RollbackSession::Config config{seat, StderrLog(side ? "P2" : "P1")};
			std::string error;
			if (!sessions[side].Start(config, &error)) {
				std::fprintf(stderr, "P%d did not start: %s\n", side + 1, error.c_str());
				CHECK(false);
			}
		}
	}

	// Polls both until GGPO runs on both, then arms the link's impairment.
	void Synchronize()
	{
		const auto deadline = ImpairedLink::Clock::now() + std::chrono::seconds(10);
		while (!(sessions[0].Running() && sessions[1].Running())) {
			CHECK(ImpairedLink::Clock::now() < deadline);
			Poll();
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		link.Arm();
	}

	void Poll()
	{
		link.Pump();
		for (RollbackSession& session : sessions) session.Poll();
		TakeCheckpoints();
		TakeInputs();
	}

	// One tick: each side below `frames` steps on its scripted input, in an
	// order that alternates so neither side is always first; then both poll.
	void Tick(int frames)
	{
		++ticks_;
		link.Pump();
		for (int i = 0; i < 2; ++i) {
			const int side = (i + ticks_) % 2;
			RollbackSession& session = sessions[side];
			if (session.Frame() < frames) session.Step(Input(side, session.Frame()));
			else session.Poll();
		}
		Poll();
	}

	// Ticks every kTickMs until both sides have played `frames` frames; false
	// on a failure or past the deadline.
	bool RunTo(int frames, std::chrono::seconds limit)
	{
		const auto deadline = ImpairedLink::Clock::now() + limit;
		auto next = ImpairedLink::Clock::now();
		while (sessions[0].Frame() < frames || sessions[1].Frame() < frames) {
			if (sessions[0].Failed() || sessions[1].Failed() || ImpairedLink::Clock::now() > deadline) return false;
			while (ImpairedLink::Clock::now() < next) {
				link.Pump();
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
			}
			next += kTickMs;
			Tick(frames);
		}
		return true;
	}

	// Polls until both sides have every input before `frames` confirmed, so
	// every checkpoint up to it is published.
	bool Settle(int frames)
	{
		const auto deadline = ImpairedLink::Clock::now() + std::chrono::seconds(10);
		while (sessions[0].LastConfirmedFrame() < frames - 1 || sessions[1].LastConfirmedFrame() < frames - 1) {
			if (ImpairedLink::Clock::now() > deadline) return false;
			Poll();
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		Poll();
		return true;
	}

private:
	SfxtInput Input(int side, int frame) const
	{
		SfxtInput input = ScriptedInput(side, frame);
		if (promptBits) input.prompt |= promptBits(side, frame);
		return input;
	}

	void TakeCheckpoints()
	{
		for (int side = 0; side < 2; ++side) {
			while (const std::optional<Checkpoint> taken = sessions[side].TakeConfirmedCheckpoint()) checkpoints[side].push_back(*taken);
		}
	}

	void TakeInputs()
	{
		for (int side = 0; side < 2; ++side) {
			const InputHistory& history = sessions[side].Inputs();
			while (static_cast<int>(inputs[side].size()) < history.Final()) {
				const FrameRecord* read = history.At(static_cast<int>(inputs[side].size()));
				CHECK(read != nullptr);
				inputs[side].push_back(*read);
			}
		}
	}

	int ticks_ = 0;
};

} // namespace sfxt::netplay::testbed
