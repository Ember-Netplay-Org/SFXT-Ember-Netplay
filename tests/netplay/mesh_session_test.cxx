// RollbackSession between four machines in one process: a 2v2 of four humans (docs/design/EMBER_2V2.md stage 2). Each
// case is one CTest test (tests/netplay/netplay.cmake), named by its argument:
//
//   config         two to four machines, each other player with an address, and a watcher served by P1.
//   delay0, delay2 2,100 frames through a full mesh of bad links (25 ms each way, 10 ms jitter, 1 datagram in 17 lost),
//                  every machine at that delay: every confirmed checkpoint equal on all four, rollbacks on every
//                  machine, none deeper than GGPO's window, no failure, no input handed to a frame that ignores it, and
//                  the pacer's rift (the mean over the three others) read on each.
//   disconnect     one machine cut off at frame 400: the other three warn, then fail as PeerLeft within 8.5 s.
//   stagger        P2 cut off, P3 3 s later, P2 back at 5 s: P1's countdown then runs to P3's drop, not P2's.
//   stalltap        P1's local HP tap refused at a four-machine prediction stall reaches all four histories once.

#include "MeshLink.hxx"
#include "MockBattle.hxx"
#include "SessionPair.hxx"
#include "netplay/PadButtons.hxx"

#include <array>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <windows.h>
#include <mmsystem.h>

using namespace sfxt::netplay;
using namespace sfxt::netplay::testbed;
using Clock = std::chrono::steady_clock;
using Failure = RollbackSession::Failure;

namespace {

constexpr int kMachines = 4;
using Mesh = MeshLink<kMachines>;
const Mesh::Shape kBadLinks = {25, 10, 17};

double SecondsSince(Clock::time_point start)
{
	return std::chrono::duration<double>(Clock::now() - start).count();
}

void __cdecl OnGgpoAssertion(const char* message)
{
	std::fprintf(stderr, "GGPO assertion: %s\n", message ? message : "");
	std::exit(1);
}

// Raw launcher, quarter circle and dragon punch. Stagger each seat so
// swapping partners cannot pass a comparison of the recorded words.
constexpr std::array<std::uint16_t, 16> kMotion = {
	kHp | kHk, 0, 2, 10, 8 | kMk, 0, 8, 2, 10 | kMp, 0, 2, 6, 4 | kMk, 0, 0, 0
};

SfxtInput MeshInput(int seat, int frame)
{
	const int offset = frame - 65 - 3 * seat;
	if (offset >= 0 && offset < static_cast<int>(kMotion.size()))
		return SfxtInput{{kMotion[static_cast<std::size_t>(offset)], 0}, 0};
	return ScriptedInput(seat, frame);
}

// Four sessions, each over its own MockBattle (machine p plays fighter p), through the mesh.
struct SessionMesh {
	std::array<MockBattle, kMachines> games;
	std::array<std::unique_ptr<RollbackSession>, kMachines> sessions;
	Mesh link;
	std::array<std::vector<Checkpoint>, kMachines> checkpoints;
	int ticks = 0;
	int machines; // the playing machines, the first of the four

	SessionMesh(const Mesh::Shape& shape, int delay, int playing = kMachines, unsigned mock = kBugNone, std::uint16_t viewer = 0)
		: games{MockBattle(mock), MockBattle(mock), MockBattle(mock), MockBattle(mock)}, link(shape), machines(playing)
	{
		static const char* const kNames[] = {"P1", "P2", "P3", "P4"};
		for (int p = 0; p < machines; ++p) {
			sessions[static_cast<std::size_t>(p)] = std::make_unique<RollbackSession>(games[static_cast<std::size_t>(p)]);
			FighterSeat seat;
			seat.player = p;
			seat.machines = machines;
			seat.localPort = link.PeerPort(p);
			if (!p && viewer) seat.watchers.push_back({static_cast<std::size_t>(machines), "127.0.0.1", viewer});
			for (int q = 0; q < machines; ++q)
				if (q != p) seat.peers[static_cast<std::size_t>(q)] = {"127.0.0.1", link.RelayPort(p, q)};
			seat.inputDelay = delay;
			std::string error;
			if (!Session(p).Start({seat, StderrLog(kNames[p])}, &error)) {
				std::fprintf(stderr, "P%d did not start: %s\n", p + 1, error.c_str());
				CHECK(false);
			}
		}
	}

	RollbackSession& Session(int p) { return *sessions[static_cast<std::size_t>(p)]; }

	bool AllRunning()
	{
		for (int p = 0; p < machines; ++p)
			if (!Session(p).Running()) return false;
		return true;
	}

	void Synchronize()
	{
		const auto deadline = Clock::now() + std::chrono::seconds(15);
		while (!AllRunning()) {
			CHECK(Clock::now() < deadline);
			Poll();
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		link.Arm();
	}

	void Poll()
	{
		link.Pump();
		for (int p = 0; p < machines; ++p) {
			Session(p).Poll();
			while (const auto taken = Session(p).TakeConfirmedCheckpoint())
				checkpoints[static_cast<std::size_t>(p)].push_back(taken->checkpoint);
		}
	}

	// Each machine below `frames` steps on its scripted input, in an order that rotates; then all poll.
	void Tick(int frames, bool rematch = false)
	{
		++ticks;
		link.Pump();
		for (int i = 0; i < machines; ++i) {
			const int p = (i + ticks) % machines;
			RollbackSession& session = Session(p);
			if (session.Frame() < frames) {
				auto input = MeshInput(p, session.Frame());
				if (session.Frame() < MockBattle::kIntroFrames)
					input.prompt |= SceneWord(Scene::Intro, p == machines - 1 && session.Frame() >= 5);
				if (rematch && session.Frame() >= 150 && session.Frame() < 240)
					input.prompt = session.Frame() < 180 + p * 5 ? sf4e::rematch::AskingBit : sf4e::rematch::ChoiceBit;
				session.Step(input);
			}
			else session.Poll();
		}
		Poll();
	}

	bool RunTo(int frames, std::chrono::seconds limit)
	{
		const auto deadline = Clock::now() + limit;
		auto next = Clock::now();
		for (;;) {
			bool done = true;
			for (int p = 0; p < machines; ++p) {
				if (Session(p).Failed() || Clock::now() > deadline) return false;
				done = done && Session(p).Frame() >= frames;
			}
			if (done) return true;
			while (Clock::now() < next) {
				link.Pump();
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
			}
			next += kTickMs;
			Tick(frames);
		}
	}

	bool Settle(int frames)
	{
		const auto deadline = Clock::now() + std::chrono::seconds(10);
		for (;;) {
			bool settled = true;
			for (int p = 0; p < machines; ++p) settled = settled && Session(p).LastConfirmedFrame() >= frames - 1;
			if (settled) break;
			if (Clock::now() > deadline) return false;
			Poll();
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		Poll();
		return true;
	}
};

void TakesTwoToFourMachines()
{
	MockBattle game;
	RollbackSession session(game);
	FighterSeat seat;
	std::string why;
	for (const int machines : {1, 5}) {
		seat.machines = machines;
		CHECK(!session.Start({seat, {}}, &why));
		CHECK(why.find("(expected 2 to 4)") != std::string::npos);
	}
	seat.machines = 4;
	seat.peers[1] = {"127.0.0.1", 7001};
	CHECK(!session.Start({seat, {}}, &why)); // player 3 has no address
	CHECK(why.find("player 3") != std::string::npos);
	seat.peers[2] = {"127.0.0.1", 7002};
	seat.machines = 3;
	CHECK(!Refusal(seat));
	seat.peers[0] = {"127.0.0.1", 7000};
	for (int player = 0; player < 3; ++player) {
		seat.player = player;
		const auto link = LinkOf(seat);
		CHECK(link && link->remote.port == (player == 1 ? 7000 : 7001));
	}
	seat.player = 0;
	seat.machines = 4;
	seat.peers[3] = {"127.0.0.1", 7003};
	seat.watchers.push_back({4, "127.0.0.1", 7004});
	CHECK(!Refusal(seat));
	seat.machines = 3;
	CHECK(!Refusal(seat));
	WatcherSeat viewer{{7004, {"127.0.0.1", 7000}}};
	for (int count : {1, 2, 3, 4, 5}) {
		viewer.machines = count;
		CHECK(Refusal(viewer).has_value() == (count < 2 || count > 4));
	}
}

// Real GGPO spectator packets must carry the partners' inputs and the same
// decisions as the fighters. After the viewer exits the mesh plays on.
void WatchesTeam(int machines)
{
	const auto port = ImpairedLink::FreePort();
	SessionMesh mesh({}, 2, machines, kBugNone, port);
	MockBattle game;
	RollbackSession viewer(game);
	WatcherSeat seat{{port, {"127.0.0.1", mesh.link.PeerPort(0)}}};
	seat.machines = machines;
	std::string why;
	CHECK(viewer.Start({seat, StderrLog("W")}, &why));
	const auto deadline = Clock::now() + std::chrono::seconds(15);
	constexpr int frames = 360;
	while (viewer.Frame() < frames) {
		CHECK(Clock::now() < deadline && !viewer.Failed());
		mesh.Tick(frames, true);
		viewer.Step(SfxtInput{});
		std::this_thread::sleep_for(kTickMs);
	}
	CHECK(mesh.Settle(frames));
	CHECK_EQ(viewer.LastInputs().machines, machines);
	CHECK(game.PlayedInputs() == mesh.games[0].PlayedInputs());
	CHECK_EQ(game.RematchEnds().first, 210);
	CHECK(game.RematchEnds() == mesh.games[0].RematchEnds());
	CHECK_EQ(game.LiveHash(HashScope::Peers), mesh.games[0].LiveHash(HashScope::Peers));
	viewer.Close();
	CHECK(mesh.RunTo(frames + 120, std::chrono::seconds(10)));
	CHECK(mesh.Settle(frames + 120));
	for (int p = 1; p < machines; ++p)
		CHECK(mesh.checkpoints[static_cast<std::size_t>(p)] == mesh.checkpoints[0]);
}

// P4 pumps network traffic but its game never produces another input.
void IdlePeer()
{
	SessionMesh mesh({}, 1);
	mesh.Synchronize();
	CHECK(mesh.RunTo(60, std::chrono::seconds(10)) && mesh.Settle(60));
	const auto start = Clock::now();
	while (!mesh.Session(0).Failed() && SecondsSince(start) < 10) {
		for (int p = 0; p < kMachines - 1; ++p) mesh.Session(p).Step({});
		mesh.Poll();
		std::this_thread::sleep_for(kTickMs);
	}
	CHECK_EQ(mesh.Session(0).GetFailure(), Failure::PeerLeft);
	CHECK(mesh.Session(0).FailureReason().find("no input progress") != std::string_view::npos);
	CHECK(SecondsSince(start) >= 8);
}

// Three nearby players and one at 130 ms RTT, varying only local delay.
// Measure steady play separately from waiting for the intro skip decision.
void OneDistantSeat(int delay)
{
	SessionMesh mesh({65, 0, 0, 3}, delay);
	mesh.Synchronize();
	CHECK(mesh.RunTo(120, std::chrono::seconds(10)));
	const auto start = Clock::now();
	const auto held = mesh.Session(0).GetStats().stalls;
	constexpr int end = 420;
	int ticks = 0;
	while (mesh.Session(0).Frame() < end) {
		CHECK(++ticks < 900);
		mesh.Tick(end);
		std::this_thread::sleep_until(start + std::chrono::microseconds(1000000LL * ticks / 60));
	}
	const auto waits = mesh.Session(0).GetStats().stalls - held;
	std::printf("130 ms, delay %d: 300 frames in %d ticks, %llu held\n", delay, ticks, static_cast<unsigned long long>(waits));
	CHECK(mesh.RunTo(end, std::chrono::seconds(5)));
	CHECK(mesh.Settle(end));
	for (int p = 1; p < kMachines; ++p)
		CHECK(mesh.checkpoints[static_cast<std::size_t>(p)] == mesh.checkpoints[0]);
	CHECK(waits < 30);
}

// Four machines agree on every confirmed checkpoint through a mesh of bad links.
void PlaysInStep(int delay, int machines = kMachines, const Mesh::Shape& shape = kBadLinks, unsigned mock = kBugNone)
{
	constexpr int kFrames = 2100; // a checkpoint every 30 frames, the last at 2,100
	const auto started = Clock::now();
	SessionMesh mesh(shape, delay, machines, mock);
	mesh.Synchronize();
	CHECK(mesh.RunTo(kFrames, std::chrono::seconds(60)));
	CHECK(mesh.Settle(kFrames));
	const std::vector<Checkpoint>& reference = mesh.checkpoints[0];
	CHECK_EQ(reference.size(), static_cast<std::size_t>(kFrames / sf4e::statehash::CheckpointInterval));
	CHECK_EQ(reference.back().frame, kFrames);
	for (int p = 0; p < machines; ++p) {
		RollbackSession& session = mesh.Session(p);
		CHECK_EQ(mesh.games[static_cast<std::size_t>(p)].IntroSkips().first, (mock & kInputsNeverIgnored) ? -1 : kPromptGateFrames);
		const RollbackSession::Stats& s = session.GetStats();
		const std::vector<Checkpoint>& mine = mesh.checkpoints[static_cast<std::size_t>(p)];
		if (mine != reference) {
			std::size_t at = 0;
			while (at < mine.size() && at < reference.size() && mine[at] == reference[at]) ++at;
			std::fprintf(stderr, "P%d: %zu checkpoints against P1's %zu; first differing entry %zu: P%d frame %d %016llx, P1 frame %d %016llx\n",
				p + 1, mine.size(), reference.size(), at, p + 1, at < mine.size() ? mine[at].frame : -1,
				at < mine.size() ? static_cast<unsigned long long>(mine[at].hash) : 0ull, at < reference.size() ? reference[at].frame : -1,
				at < reference.size() ? static_cast<unsigned long long>(reference[at].hash) : 0ull);
		}
		if (mine != reference) {
			// Did GGPO hand the machines different inputs, or did equal inputs play differently?
			const auto& a = mesh.games[0].PlayedInputs();
			const auto& b = mesh.games[static_cast<std::size_t>(p)].PlayedInputs();
			std::size_t f = 0;
			while (f < a.size() && f < b.size() && a[f] == b[f]) ++f;
			if (f < a.size() && f < b.size())
				std::fprintf(stderr, "P%d played other inputs than P1 first at frame %zu: P1 %04x %04x %04x %04x, P%d %04x %04x %04x %04x\n", p + 1, f,
					a[f].machine[0].pad[0], a[f].machine[1].pad[0], a[f].machine[2].pad[0], a[f].machine[3].pad[0], p + 1,
					b[f].machine[0].pad[0], b[f].machine[1].pad[0], b[f].machine[2].pad[0], b[f].machine[3].pad[0]);
			else
				std::fprintf(stderr, "P%d played the same inputs as P1 on every frame\n", p + 1);
		}
		CHECK(mine == reference);
		CHECK_EQ(mesh.games[static_cast<std::size_t>(p)].LiveHash(HashScope::Peers), mesh.games[0].LiveHash(HashScope::Peers));
		CHECK(!session.Failed());
		CHECK_EQ(session.Frame(), kFrames);
		CHECK(s.rollbacks > 0);
		CHECK(s.deepest <= GGPO_MAX_PREDICTION_FRAMES);
		CHECK_EQ(mesh.games[static_cast<std::size_t>(p)].InputViolations(), 0);
		CHECK_EQ(session.LastInputs().machines, machines);
		const auto& history = mesh.games[static_cast<std::size_t>(p)].PlayedInputs();
		for (int seat = 0; seat < machines; ++seat) {
			const auto slot = static_cast<std::size_t>(seat);
			const auto start = static_cast<std::size_t>(65 + 3 * seat + delay);
			for (std::size_t i = 0; i < kMotion.size(); ++i)
				CHECK_EQ(history.at(start + i).machine[slot].pad[0], kMotion[i]);
		}
		CHECK(session.ReadRift().has_value());
		std::printf("delay %d P%d: %llu frames, %llu rollbacks, deepest %d, %llu replayed, %llu held, ping %d ms, rounds %d:%d\n",
			delay, p + 1, static_cast<unsigned long long>(s.advanced), static_cast<unsigned long long>(s.rollbacks), s.deepest,
			static_cast<unsigned long long>(s.resimulated), static_cast<unsigned long long>(s.stalls), session.ReadRift()->pingMs,
			mesh.games[static_cast<std::size_t>(p)].RoundsWon(0), mesh.games[static_cast<std::size_t>(p)].RoundsWon(1));
	}
	std::printf("%d machines, delay %d: %zu checkpoints equal on all, link passed %llu dropped %llu, %.1f s\n", machines, delay, reference.size(),
		static_cast<unsigned long long>(mesh.link.Passed()), static_cast<unsigned long long>(mesh.link.Dropped()),
		SecondsSince(started));
}

// The last partner drops: all remaining machines fail as PeerLeft in both 2v2 and 2v1.
void LosesAPeer(int machines)
{
	SessionMesh mesh(kBadLinks, 0, machines);
	mesh.Synchronize();
	CHECK(mesh.RunTo(400, std::chrono::seconds(30)));
	const int dropped = machines - 1;
	mesh.link.CutOff(dropped);
	const auto cut = Clock::now();
	std::array<double, kMachines> failedAfter{-1, -1, -1, -1};
	bool warned = false;
	while (SecondsSince(cut) < 9.0) {
		mesh.Tick(std::numeric_limits<int>::max());
		warned = warned || mesh.Session(0).LinkState().warning;
		bool allFailed = true;
		for (int p = 0; p < dropped; ++p) {
			if (failedAfter[static_cast<std::size_t>(p)] < 0 && mesh.Session(p).Failed()) failedAfter[static_cast<std::size_t>(p)] = SecondsSince(cut);
			allFailed = allFailed && failedAfter[static_cast<std::size_t>(p)] >= 0;
		}
		if (allFailed) break;
		std::this_thread::sleep_for(kTickMs);
	}
	CHECK(warned);
	for (int p = 0; p < dropped; ++p) {
		CHECK(failedAfter[static_cast<std::size_t>(p)] > 0 && failedAfter[static_cast<std::size_t>(p)] <= 8.5);
		CHECK_EQ(mesh.Session(p).GetFailure(), Failure::PeerLeft);
		std::printf("disconnect: P%d failed %.2f s after P%d was cut off (%.*s)\n", p + 1, failedAfter[static_cast<std::size_t>(p)], machines,
			static_cast<int>(mesh.Session(p).FailureReason().size()), mesh.Session(p).FailureReason().data());
	}
}

// Two interruptions that overlap: once the first fighter is back, P1's countdown is the one still open (P3's), which
// GGPO drops last, not the countdown the first interruption started.
void CountsToTheFirstDrop()
{
	SessionMesh mesh(Mesh::Shape{}, 0);
	mesh.Synchronize();
	CHECK(mesh.RunTo(400, std::chrono::seconds(30)));
	mesh.link.CutOff(1);
	const auto cut = Clock::now();
	const auto tickTo = [&](double seconds) {
		while (SecondsSince(cut) < seconds) {
			mesh.Tick(std::numeric_limits<int>::max());
			std::this_thread::sleep_for(kTickMs);
		}
	};
	tickTo(3.0);
	mesh.link.CutOff(2);
	tickTo(5.0);
	mesh.link.Restore(1);
	tickTo(6.5);
	const RollbackSession::Link link = mesh.Session(0).LinkState();
	CHECK(link.warning);
	CHECK(!mesh.Session(0).Failed());
	// P3 went quiet at 3 s and is dropped near 11 s: about 4.5 s left. P2's countdown would be near 1.5 s.
	CHECK(link.disconnectCountdownMs > 3500);
	// The HUD's own link per fighter: P3 (GGPO player 2) still interrupted, P2 back.
	CHECK(link.interrupted[2] && !link.interrupted[1] && !link.interrupted[3]);
	std::printf("stagger: P1's countdown %d ms at 6.5 s, P3 cut at 3 s\n", link.disconnectCountdownMs);
}

// Four-seat prediction stall: P1 reaches the real barrier while P2..P4 are held; a local HP tap refused at the barrier
// is accepted once, with the same frame in all four InputHistories, the next frame stays the scripted input, and all
// four checkpoints agree. The successful call after the stall submits neutral, so the HP can only be the latched tap.
void TapDuringStallFourMachines()
{
	using Step = RollbackSession::StepResult;
	SessionMesh mesh({0, 0, 0}, 0);
	mesh.Synchronize();
	CHECK(mesh.RunTo(60, std::chrono::seconds(10)) && mesh.Settle(60));
	RollbackSession& p1 = mesh.Session(0);
	while (p1.Step({}) == Step::Advanced) CHECK(p1.Frame() < 80);
	const int stalled = p1.Frame();
	CHECK(!mesh.games[0].InputsIgnored());
	CHECK(p1.Step(SfxtInput{{kHp, 0}, 0}) == Step::PredictionStall);
	CHECK(p1.Step({}) == Step::PredictionStall && p1.Frame() == stalled);
	CHECK(mesh.RunTo(stalled, std::chrono::seconds(10)));
	CHECK(mesh.Settle(stalled));
	CHECK(p1.Step(SfxtInput{{0, 0}, 0}) == Step::Advanced); // neutral here: the HP must be the latched tap
	CHECK(mesh.RunTo(stalled + 30, std::chrono::seconds(10)));
	CHECK(mesh.Settle(stalled + 30));
	for (int p = 0; p < kMachines; ++p) {
		const InputHistory& history = mesh.Session(p).Inputs();
		const FrameRecord* at = history.At(stalled);
		CHECK(at != nullptr);
		if (at) CHECK_EQ(at->inputs.machine[0].pad[0], kHp);
		const FrameRecord* next = history.At(stalled + 1);
		CHECK(next != nullptr);
		if (next) CHECK_EQ(next->inputs.machine[0].pad[0], MeshInput(0, stalled + 1).pad[0]);
		CHECK(mesh.checkpoints[static_cast<std::size_t>(p)] == mesh.checkpoints[0]);
	}
}

} // namespace

int main(int argc, char** argv)
{
	CHECK(argc <= 2);
	WSADATA winsock{};
	CHECK(WSAStartup(MAKEWORD(2, 2), &winsock) == 0);
	timeBeginPeriod(1);
	ggpo_set_assert_handler(OnGgpoAssertion);
	const char* which = argc == 2 ? argv[1] : "config";
	if (!std::strcmp(which, "config")) TakesTwoToFourMachines();
	else if (!std::strcmp(which, "idle-peer")) IdlePeer();
	else if (!std::strcmp(which, "distant")) for (int delay : {1, 3, 4}) OneDistantSeat(delay);
	else if (!std::strcmp(which, "watch-team")) { WatchesTeam(3); WatchesTeam(4); }
	else if (!std::strcmp(which, "trio-delay0")) PlaysInStep(0, 3);
	else if (!std::strcmp(which, "trio-delay2")) PlaysInStep(2, 3);
	else if (!std::strcmp(which, "delay0")) PlaysInStep(0);
	else if (!std::strcmp(which, "delay2")) PlaysInStep(2);
	else if (!std::strcmp(which, "pair-delay0")) PlaysInStep(0, 2);            // a 1v1 through the same mesh
	else if (!std::strcmp(which, "clean-delay0")) PlaysInStep(0, kMachines, {}); // four machines, no impairment
	else if (!std::strcmp(which, "noignore-delay0")) PlaysInStep(0, kMachines, kBadLinks, kInputsNeverIgnored); // GGPO's ignored inputs unused
	else if (!std::strcmp(which, "disconnect")) LosesAPeer(kMachines);
	else if (!std::strcmp(which, "trio-disconnect")) LosesAPeer(3);
	else if (!std::strcmp(which, "stalltap")) TapDuringStallFourMachines();
	else if (!std::strcmp(which, "stagger")) CountsToTheFirstDrop();
	else CHECK(!"unknown case");
	timeEndPeriod(1);
	WSACleanup();
	std::printf("mesh session %s: passed\n", which);
	return 0;
}
