// Two RollbackSessions in one process, each over a GameBattle on its own fake SFxT battle (FakeSfxt.hxx), through an
// impaired loopback link (tests/netplay/ImpairedLink.hxx): the whole stack as two machines run it (GGPO -> session ->
// GameBattle -> SimFrame -> the game's update through the hooks -> the stores), with the local pad read through the
// game's own readPads and every rollback GGPO runs inside its polls. Every confirmed checkpoint must be equal on both,
// both must take the same result from the same confirmed frame, and AfterFrame must run once per advanced outer frame.
// Run without an argument (delay 0) or with "delay2".

#include <winsock2.h>
#include <windows.h>
#include <mmsystem.h>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <optional>
#include <thread>
#include <vector>

#include "FakeSfxt.hxx"
#include "ImpairedLink.hxx"
#include "netplay/RollbackSession.hxx"
#include "test_support.hxx"

using namespace sfxt_test;
using namespace sfxt::netplay;
using sfxt::netplay::testbed::ImpairedLink;
using sfxt::battle::BattleResult;
using sfxt::battle::BattleStep;

namespace {

using Clock = std::chrono::steady_clock;
constexpr int kFrames = 1800;
constexpr std::chrono::milliseconds kTick{4}; // four times the game's rate: rollbacks on most frames over 25 ms
const ImpairedLink::Shape kBadLink = {25, 10, 17};

// What side `side` holds on its controller on frame `frame`: moves held for 3 (P1) or 4 (P2) frames.
std::uint16_t ScriptedPad(int side, int frame) {
	static constexpr std::uint16_t kMoves[] = {kForward, kForward | kPunch, kPunch, 0, kForward, kBack, kForward | kPunch, kPunch};
	const std::uint32_t segment = static_cast<std::uint32_t>(frame) / static_cast<std::uint32_t>(3 + side);
	return kMoves[(segment * 2654435761u ^ static_cast<std::uint32_t>(side + 1) * 0x9e3779b9u) >> 29];
}

struct AfterFrames final : sfxt::battle::StepClock {
	std::uint64_t count = 0;
	void Timed(BattleStep step, double) override { count += step == BattleStep::AfterFrame; }
};

void __cdecl OnGgpoAssertion(const char* message) {
	std::fprintf(stderr, "GGPO assertion: %s\n", message ? message : "");
	std::exit(1);
}

struct Pair {
	FakeSfxt battles[2];
	RollbackSession sessions[2]{RollbackSession(battles[0].Game()), RollbackSession(battles[1].Game())};
	AfterFrames afterFrames[2];
	ImpairedLink link{kBadLink};
	std::vector<Checkpoint> checkpoints[2];
	std::optional<BattleResult> results[2];
	int ticks = 0;

	explicit Pair(int delay) {
		for (int side = 0; side < 2; ++side) {
			std::string why;
			CHECK(battles[side].Game().Bind(battles[side].System(), 0xC0FFEE, &why));
			battles[side].Game().SetStepClock(&afterFrames[side]);
			sfxt::netplay::FighterSeat seat;
			seat.player = side;
			seat.inputDelay = delay;
			seat.localPort = link.PeerPort(side);
			seat.peers[static_cast<std::size_t>(1 - side)] = {"127.0.0.1", link.RelayPort()};
			const RollbackSession::Config config{seat, {}};
			std::string error;
			CHECK(sessions[side].Start(config, &error));
		}
	}

	void Poll() {
		link.Pump();
		for (int side = 0; side < 2; ++side) {
			sessions[side].Poll();
			while (const std::optional<Checkpoint> taken = sessions[side].TakeConfirmedCheckpoint()) checkpoints[side].push_back(*taken);
			// One game, no prompt words: the battle's only event is its result.
			if (results[side]) continue;
			if (const std::optional<sfxt::battle::GameEvent> event = battles[side].Game().TakeConfirmedEvent(sessions[side].LastConfirmedFrame()))
				results[side] = std::get<BattleResult>(*event);
		}
	}

	// One outer frame of one side: the game calls its update, the driver steps the session on the controller's pad.
	void Step(int side) {
		FakeSfxt& battle = battles[side];
		RollbackSession& session = sessions[side];
		battle.hardware = {};
		battle.hardware[static_cast<std::size_t>(side)] = ScriptedPad(side, session.Frame());
		FakeProcess::Get().Drive().onUpdate = [&](BattleUpdate&) {
			SfxtInput input;
			input.pad[0] = battle.Game().ReadLocalPad(side);
			session.Step(input);
			return battle.Game().LastUpdateResult();
		};
		FakeProcess::Get().CallUpdate(battle.System());
		FakeProcess::Get().Drive().onUpdate = nullptr;
	}

	bool Run() {
		const auto deadline = Clock::now() + std::chrono::seconds(60);
		while (!(sessions[0].Running() && sessions[1].Running())) {
			if (Clock::now() > deadline) return false;
			Poll();
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		link.Arm();
		auto next = Clock::now();
		while (sessions[0].Frame() < kFrames || sessions[1].Frame() < kFrames) {
			if (sessions[0].Failed() || sessions[1].Failed() || Clock::now() > deadline) return false;
			while (Clock::now() < next) {
				link.Pump();
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
			}
			next += kTick;
			++ticks;
			for (int i = 0; i < 2; ++i) {
				const int side = (i + ticks) % 2;
				if (sessions[side].Frame() < kFrames) Step(side);
			}
			Poll();
		}
		while (sessions[0].LastConfirmedFrame() < kFrames - 1 || sessions[1].LastConfirmedFrame() < kFrames - 1) {
			if (Clock::now() > deadline) return false;
			Poll();
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		Poll();
		return true;
	}
};

void PlaysInStep(int delay) {
	Pair pair(delay);
	CHECK(pair.Run());
	CHECK(!pair.checkpoints[0].empty());
	CHECK(pair.checkpoints[0] == pair.checkpoints[1]);
	CHECK_EQ(pair.checkpoints[0].size(), static_cast<std::size_t>(kFrames / sf4e::statehash::CheckpointInterval));
	CHECK(pair.results[0].has_value() && pair.results[1].has_value());
	CHECK(pair.results[0]->stateFrame == pair.results[1]->stateFrame);
	CHECK(pair.results[0]->roundsWon[0] == pair.results[1]->roundsWon[0]);
	CHECK(pair.results[0]->roundsWon[1] == pair.results[1]->roundsWon[1]);
	CHECK(pair.results[0]->winnerSide == pair.results[1]->winnerSide);
	std::uint64_t rollbacks = 0;
	for (int side = 0; side < 2; ++side) {
		const RollbackSession::Stats& stats = pair.sessions[side].GetStats();
		CHECK(!pair.sessions[side].Failed());
		CHECK(!pair.battles[side].Game().Failure());
		CHECK(!pair.battles[side].soundRestored);
		CHECK_EQ(pair.afterFrames[side].count, stats.advanced); // once per advanced outer frame, never per replayed one
		CHECK(stats.deepest <= 8);
		rollbacks += stats.rollbacks;
		std::printf("delay %d P%d: %llu frames, %llu rollbacks, deepest %d, %llu replayed; result at %d, rounds %d-%d\n", delay,
		            side + 1, static_cast<unsigned long long>(stats.advanced), static_cast<unsigned long long>(stats.rollbacks),
		            stats.deepest, static_cast<unsigned long long>(stats.resimulated), pair.results[side]->stateFrame,
		            pair.results[side]->roundsWon[0], pair.results[side]->roundsWon[1]);
	}
	CHECK(rollbacks >= 100);
	std::printf("delay %d: %zu equal checkpoints, %llu rollbacks\n", delay, pair.checkpoints[0].size(),
	            static_cast<unsigned long long>(rollbacks));
	for (FakeSfxt& battle : pair.battles) battle.Game().Unbind();
}

} // namespace

int main(int argc, char** argv) {
	CHECK(argc <= 2);
	const char* which = argc == 2 ? argv[1] : "delay0";
	WSADATA winsock{};
	CHECK(WSAStartup(MAKEWORD(2, 2), &winsock) == 0);
	timeBeginPeriod(1);
	ggpo_set_assert_handler(OnGgpoAssertion);
	if (!std::strcmp(which, "delay0")) PlaysInStep(0);
	else if (!std::strcmp(which, "delay2")) PlaysInStep(2);
	else CHECK(!"unknown case");
	timeEndPeriod(1);
	WSACleanup();
	std::printf("game battle session %s: passed\n", which);
	return 0;
}
