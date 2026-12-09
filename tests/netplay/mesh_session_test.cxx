// RollbackSession between four machines in one process: a 2v2 of four humans (docs/design/EMBER_2V2.md stage 2). Each
// case is one CTest test (tests/netplay/netplay.cmake), named by its argument:
//
//   config         a fighter's seat is two or four machines, each other player with an address, and no watchers at four.
//   delay0, delay2 2,100 frames through a full mesh of bad links (25 ms each way, 10 ms jitter, 1 datagram in 17 lost),
//                  every machine at that delay: every confirmed checkpoint equal on all four, rollbacks on every
//                  machine, none deeper than GGPO's window, no failure, no input handed to a frame that ignores it, and
//                  the pacer's rift (the mean over the three others) read on each.
//   disconnect     one machine cut off at frame 400: the other three warn, then fail as PeerLeft within 8.5 s.
//   stagger        P2 cut off, P3 3 s later, P2 back at 5 s: P1's countdown then runs to P3's drop, not P2's.

#include "MeshLink.hxx"
#include "MockBattle.hxx"
#include "SessionPair.hxx"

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

// Four sessions, each over its own MockBattle (machine p plays fighter p), through the mesh.
struct SessionMesh {
	std::array<MockBattle, kMachines> games;
	std::array<std::unique_ptr<RollbackSession>, kMachines> sessions;
	Mesh link;
	std::array<std::vector<Checkpoint>, kMachines> checkpoints;
	int ticks = 0;
	int machines; // the playing machines, the first of the four

	SessionMesh(const Mesh::Shape& shape, int delay, int playing = kMachines, unsigned mock = kBugNone)
		: games{MockBattle(mock), MockBattle(mock), MockBattle(mock), MockBattle(mock)}, link(shape), machines(playing)
	{
		static const char* const kNames[] = {"P1", "P2", "P3", "P4"};
		for (int p = 0; p < machines; ++p) {
			sessions[static_cast<std::size_t>(p)] = std::make_unique<RollbackSession>(games[static_cast<std::size_t>(p)]);
			FighterSeat seat;
			seat.player = p;
			seat.machines = machines;
			seat.localPort = link.PeerPort(p);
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
			while (const std::optional<Checkpoint> taken = Session(p).TakeConfirmedCheckpoint())
				checkpoints[static_cast<std::size_t>(p)].push_back(*taken);
		}
	}

	// Each machine below `frames` steps on its scripted input, in an order that rotates; then all poll.
	void Tick(int frames)
	{
		++ticks;
		link.Pump();
		for (int i = 0; i < machines; ++i) {
			const int p = (i + ticks) % machines;
			RollbackSession& session = Session(p);
			if (session.Frame() < frames) session.Step(ScriptedInput(p, session.Frame()));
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

void TakesTwoOrFourMachines()
{
	MockBattle game;
	RollbackSession session(game);
	FighterSeat seat;
	std::string why;
	for (const int machines : {1, 3, 5}) {
		seat.machines = machines;
		CHECK(!session.Start({seat, {}}, &why));
		CHECK(why.find("(2, or 4 at a table of pairs)") != std::string::npos);
	}
	seat.machines = 4;
	seat.peers[1] = {"127.0.0.1", 7001};
	CHECK(!session.Start({seat, {}}, &why)); // player 3 has no address
	CHECK(why.find("player 3") != std::string::npos);
	seat.peers[2] = {"127.0.0.1", 7002};
	seat.peers[3] = {"127.0.0.1", 7003};
	seat.watchers.push_back({1, "127.0.0.1", 7004});
	CHECK(!session.Start({seat, {}}, &why));
	CHECK(why.find("no watchers") != std::string::npos);
	std::printf("config: a fighter's seat of two or four machines, no watchers at a table of pairs\n");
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

// One machine cut off: every other one warns, then fails as PeerLeft (a 2v2 ends for all four: EMBER_2V2.md 2.4).
void LosesAPeer()
{
	SessionMesh mesh(kBadLinks, 0);
	mesh.Synchronize();
	CHECK(mesh.RunTo(400, std::chrono::seconds(30)));
	mesh.link.CutOff(3);
	const auto cut = Clock::now();
	std::array<double, kMachines> failedAfter{-1, -1, -1, -1};
	bool warned = false;
	while (SecondsSince(cut) < 9.0) {
		mesh.Tick(std::numeric_limits<int>::max());
		warned = warned || mesh.Session(0).LinkState().warning;
		bool allFailed = true;
		for (int p = 0; p < 3; ++p) {
			if (failedAfter[static_cast<std::size_t>(p)] < 0 && mesh.Session(p).Failed()) failedAfter[static_cast<std::size_t>(p)] = SecondsSince(cut);
			allFailed = allFailed && failedAfter[static_cast<std::size_t>(p)] >= 0;
		}
		if (allFailed) break;
		std::this_thread::sleep_for(kTickMs);
	}
	CHECK(warned);
	for (int p = 0; p < 3; ++p) {
		CHECK(failedAfter[static_cast<std::size_t>(p)] > 0 && failedAfter[static_cast<std::size_t>(p)] <= 8.5);
		CHECK_EQ(mesh.Session(p).GetFailure(), Failure::PeerLeft);
		std::printf("disconnect: P%d failed %.2f s after P4 was cut off (%.*s)\n", p + 1, failedAfter[static_cast<std::size_t>(p)],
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

} // namespace

int main(int argc, char** argv)
{
	CHECK(argc <= 2);
	WSADATA winsock{};
	CHECK(WSAStartup(MAKEWORD(2, 2), &winsock) == 0);
	timeBeginPeriod(1);
	ggpo_set_assert_handler(OnGgpoAssertion);
	const char* which = argc == 2 ? argv[1] : "config";
	if (!std::strcmp(which, "config")) TakesTwoOrFourMachines();
	else if (!std::strcmp(which, "delay0")) PlaysInStep(0);
	else if (!std::strcmp(which, "delay2")) PlaysInStep(2);
	else if (!std::strcmp(which, "pair-delay0")) PlaysInStep(0, 2);            // a 1v1 through the same mesh
	else if (!std::strcmp(which, "clean-delay0")) PlaysInStep(0, kMachines, {}); // four machines, no impairment
	else if (!std::strcmp(which, "noignore-delay0")) PlaysInStep(0, kMachines, kBadLinks, kInputsNeverIgnored); // GGPO's ignored inputs unused
	else if (!std::strcmp(which, "disconnect")) LosesAPeer();
	else if (!std::strcmp(which, "stagger")) CountsToTheFirstDrop();
	else CHECK(!"unknown case");
	timeEndPeriod(1);
	WSACleanup();
	std::printf("mesh session %s: passed\n", which);
	return 0;
}
