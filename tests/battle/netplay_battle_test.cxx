// NetplayBattle (src/battle/NetplayBattle.hxx) over the fake SFxT battle (FakeSfxt.hxx): its phases as the room's side
// drives them, with the match flow a test's own (which battle is launched, which leaves were asked for). The two-machine
// cases run two NetplayBattles over two fake battles through an impaired loopback link (real GGPO), each stepped by the
// game's update through the hooks as the game does, and polled at its frame end. Cases, by argument:
//   phases    (no argument) arming before the battle exists, the battle appearing and held, a peer that never synchronises, leaving
//             in each phase before the session runs, a held battle whose match is gone (no GGPO peer needed)
//   match     a whole match at delay 2: the same result on both, taken on a confirmed frame only; every checkpoint
//             equal; the outro steps on; leaving after the result keeps it a finished match
//   failure   a state failure on one machine (its input ring wiped mid-match): its session fails, the battle leaves alone

#include <winsock2.h>
#include <windows.h>
#include <mmsystem.h>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <thread>
#include <utility>
#include <vector>

#include "FakeSfxt.hxx"
#include "ImpairedLink.hxx"
#include "battle/NetplayBattle.hxx"
#include "test_support.hxx"

using namespace sfxt_test;
using sfxt::battle::BattlePhase;
using sfxt::battle::Ending;
using sfxt::battle::MatchFlow;
using sfxt::battle::NetplayBattle;
using sfxt::battle::SessionPlan;
using sfxt::game::LeaveAnswer;
using sfxt::game::LeaveReason;
using sfxt::netplay::testbed::ImpairedLink;

namespace {

using Clock = std::chrono::steady_clock;
constexpr std::uint32_t kSeed = 0xC0FFEE;
constexpr std::chrono::milliseconds kTick{4};

// The test's match flow: the next update's battle is the launched one when `launched` is set; every leave is recorded.
struct Flow {
	static inline bool launched = false;
	static inline std::vector<LeaveReason> leaves;
	static bool Take() { return std::exchange(launched, false); }
	static LeaveAnswer Leave(LeaveReason reason) {
		leaves.push_back(reason);
		return LeaveAnswer::Pending;
	}
};
constexpr MatchFlow kFlow{&Flow::Take, &Flow::Leave};

// What side `side` holds on its controller on frame `frame`: moves held for 3 (P1) or 4 (P2) frames.
std::uint16_t ScriptedPad(int side, int frame) {
	static constexpr std::uint16_t kMoves[] = {kForward, kForward | kPunch, kPunch, 0, kForward, kBack, kForward | kPunch, kPunch};
	const std::uint32_t segment = static_cast<std::uint32_t>(frame) / static_cast<std::uint32_t>(3 + side);
	return kMoves[(segment * 2654435761u ^ static_cast<std::uint32_t>(side + 1) * 0x9e3779b9u) >> 29];
}

void __cdecl OnGgpoAssertion(const char* message) {
	std::fprintf(stderr, "GGPO assertion: %s\n", message ? message : "");
	std::exit(1);
}

// The netplay lines of a machine, on stderr (ctest shows them for a failed case).
sfxt::netplay::LogSink Lines(const char* who) {
	return [who](std::string_view line) { std::fprintf(stderr, "[%s] %.*s\n", who, static_cast<int>(line.size()), line.data()); };
}

// One machine: its fake battle and the NetplayBattle the game's update goes to.
struct Machine {
	FakeSfxt battle;
	NetplayBattle netplay;
	explicit Machine(const char* who = "P1") : netplay(battle.Game(), kFlow, Lines(who)) {}

	// One update of the game (through the hooks), as the battle's own frame calls it.
	void Update() {
		FakeProcess::Get().Drive().onUpdate = [this](sfxt::game::BattleUpdate& update) { return netplay.Update(update); };
		FakeProcess::Get().CallUpdate(battle.System());
		FakeProcess::Get().Drive().onUpdate = nullptr;
	}
	// The first update after its Versus was launched for it.
	void Launch() {
		Flow::launched = true;
		Update();
		CHECK(!Flow::launched);
	}
	void Gone() { netplay.BattleGone(battle.System()); }
};

void ArmingBeforeTheBattleExistsHoldsItsFirstFrame() {
	Machine m;
	CHECK(m.netplay.Arm(kSeed));
	CHECK(!m.netplay.Arm(kSeed)); // one match at a time
	std::string why;
	CHECK(!m.netplay.StartSession({}, &why)); // no battle waits for it yet
	m.Update();                               // another battle (not the launched one): the game's own update
	CHECK_EQ(m.battle.updates, 1);
	CHECK(m.netplay.Phase() == BattlePhase::Armed);
	m.Launch();
	CHECK(m.netplay.Phase() == BattlePhase::Loaded);
	CHECK(m.battle.Game().Bound());
	for (int i = 0; i < 20; ++i) m.Update();
	CHECK_EQ(m.battle.updates, 1); // held at its first frame
	CHECK(!m.netplay.TakeEnding());
	// Left before its session: the battle leaves and runs alone; the match ends left, with no session.
	Flow::leaves.clear();
	m.netplay.Leave(LeaveReason::Aborted);
	CHECK(Flow::leaves == std::vector<LeaveReason>{LeaveReason::Aborted});
	CHECK(m.netplay.Phase() == BattlePhase::Alone);
	CHECK(!m.battle.Game().Bound());
	m.Update();
	CHECK_EQ(m.battle.updates, 2);
	m.Gone();
	const std::optional<Ending> ending = m.netplay.TakeEnding();
	CHECK(ending && ending->kind == Ending::Kind::Left && !ending->sessionStarted);
	CHECK(m.netplay.Phase() == BattlePhase::Idle);
}

void AMatchDroppedBeforeItsBattleIsNotPlayed() {
	Machine m;
	CHECK(m.netplay.Arm(kSeed));
	m.netplay.Disarm();
	std::optional<Ending> ending = m.netplay.TakeEnding();
	CHECK(ending && ending->kind == Ending::Kind::NotPlayed);
	CHECK(m.netplay.Phase() == BattlePhase::Idle);
	// Left while its Versus is being entered: the flow is asked to leave too.
	Flow::leaves.clear();
	CHECK(m.netplay.Arm(kSeed));
	m.netplay.Leave(LeaveReason::PeerLost);
	CHECK(Flow::leaves == std::vector<LeaveReason>{LeaveReason::PeerLost});
	ending = m.netplay.TakeEnding();
	CHECK(ending && ending->kind == Ending::Kind::NotPlayed);
	m.Update(); // nothing claims the next battle
	CHECK_EQ(m.battle.updates, 1);
}

// A plan whose local side is not 0 or 1 is refused before anything indexes the remotes by it; the battle still waits.
void APlanWithNoRealSideIsRefused() {
	Machine m;
	CHECK(m.netplay.Arm(kSeed));
	m.Launch();
	SessionPlan plan;
	plan.localSide = 2;
	std::string why;
	CHECK(!m.netplay.StartSession(plan, &why));
	CHECK(why.find("local side 2") != std::string::npos);
	CHECK(m.netplay.Phase() == BattlePhase::Loaded);
	m.netplay.Leave(LeaveReason::Aborted);
	m.Gone();
}

void APeerThatNeverSynchronisesHoldsTheBattleUntilItIsLeft() {
	Machine m;
	CHECK(m.netplay.Arm(kSeed));
	m.Launch();
	ImpairedLink nobody({0, 0, 0}); // its relay answers nothing: no peer behind it
	SessionPlan plan;
	plan.localSide = 1;
	plan.localPort = nobody.PeerPort(1);
	plan.remote = {"127.0.0.1", nobody.PeerPort(0)};
	std::string why;
	CHECK(m.netplay.StartSession(plan, &why));
	CHECK(m.netplay.Phase() == BattlePhase::Synchronizing);
	for (int i = 0; i < 100; ++i) {
		m.Update();
		m.netplay.BeforeLimiter();
		std::this_thread::sleep_for(std::chrono::milliseconds(2));
	}
	CHECK_EQ(m.battle.updates, 0);
	CHECK(m.netplay.Phase() == BattlePhase::Synchronizing);
	CHECK(!m.netplay.Session().Running());
	Flow::leaves.clear();
	m.netplay.Leave(LeaveReason::Aborted);
	CHECK(Flow::leaves == std::vector<LeaveReason>{LeaveReason::Aborted});
	CHECK(!m.netplay.Session().Live());
	m.Update();
	CHECK_EQ(m.battle.updates, 1);
	m.Gone();
	const std::optional<Ending> ending = m.netplay.TakeEnding();
	CHECK(ending && ending->kind == Ending::Kind::Left && ending->sessionStarted);
}

// The room's match failed (or its room closed) while the battle waited for its session: the runtime's teardown has no
// live session to end, so the battle hears it through MatchGone and leaves; an armed match and an idle machine ignore it.
void ABattleHeldForAMatchThatIsGoneLeaves() {
	Machine m;
	m.netplay.MatchGone(); // idle
	CHECK(m.netplay.Phase() == BattlePhase::Idle);
	CHECK(m.netplay.Arm(kSeed));
	Flow::leaves.clear();
	m.netplay.MatchGone(); // armed: the room drops it (DropNextBattle), not this
	CHECK(m.netplay.Phase() == BattlePhase::Armed);
	CHECK(Flow::leaves.empty());
	m.Launch();
	CHECK(m.netplay.Phase() == BattlePhase::Loaded);
	m.netplay.MatchGone();
	CHECK(Flow::leaves == std::vector<LeaveReason>{LeaveReason::Aborted});
	CHECK(m.netplay.Phase() == BattlePhase::Alone);
	m.netplay.MatchGone(); // asked once
	CHECK_EQ(Flow::leaves.size(), std::size_t{1});
	m.Update();
	m.Gone();
	const std::optional<Ending> ending = m.netplay.TakeEnding();
	CHECK(ending && ending->kind == Ending::Kind::Left && !ending->sessionStarted);
	// Gone while the session synchronises with a peer that never answers: the session is live, so the room's teardown
	// aborts it (here as the runtime's Retire does: Leave), not MatchGone.
	CHECK(m.netplay.Arm(kSeed));
	m.Launch();
	ImpairedLink nobody({0, 0, 0});
	SessionPlan plan;
	plan.localSide = 0;
	plan.localPort = nobody.PeerPort(0);
	plan.remote = {"127.0.0.1", nobody.PeerPort(1)};
	std::string why;
	CHECK(m.netplay.StartSession(plan, &why));
	CHECK(m.netplay.Phase() == BattlePhase::Synchronizing);
	Flow::leaves.clear();
	m.netplay.MatchGone();
	CHECK(Flow::leaves.empty());
	CHECK(m.netplay.Phase() == BattlePhase::Synchronizing);
	CHECK(m.netplay.Session().Live());
	m.netplay.Leave(LeaveReason::Aborted);
	CHECK(Flow::leaves == std::vector<LeaveReason>{LeaveReason::Aborted});
	CHECK(!m.netplay.Session().Live());
	m.Update();
	m.Gone();
	const std::optional<Ending> second = m.netplay.TakeEnding();
	CHECK(second && second->kind == Ending::Kind::Left && second->sessionStarted);
}

// Two machines through an impaired link, each launched and started as the room starts them.
struct Pair {
	Machine machines[2]{Machine("P1"), Machine("P2")};
	ImpairedLink link{{25, 10, 17}};
	std::vector<sfxt::battle::BattleResult> results[2];
	int ticks = 0;

	explicit Pair(int delay) {
		for (int side = 0; side < 2; ++side) {
			Machine& m = machines[side];
			CHECK(m.netplay.Arm(kSeed));
			m.Launch();
			SessionPlan plan;
			plan.localSide = side;
			plan.inputDelay = delay;
			plan.localPort = link.PeerPort(side);
			plan.remote = {"127.0.0.1", link.RelayPort()};
			std::string why;
			CHECK(m.netplay.StartSession(plan, &why));
		}
	}

	// One tick: each machine's game update (its controller holding the script), then its frame end.
	void Tick() {
		++ticks;
		link.Pump();
		for (int i = 0; i < 2; ++i) {
			const int side = (i + ticks) % 2;
			Machine& m = machines[side];
			m.battle.hardware = {};
			m.battle.hardware[NetplayBattle::kLocalPadSlot] = ScriptedPad(side, m.netplay.Session().Frame());
			m.Update();
		}
		link.Pump();
		for (int side = 0; side < 2; ++side) {
			machines[side].netplay.BeforeLimiter();
			if (const auto result = machines[side].netplay.TakeResult()) results[side].push_back(*result);
		}
	}

	// Ticks every kTick until `done` holds; false past the deadline.
	template <class Done> bool RunUntil(Done done, std::chrono::seconds limit) {
		const auto deadline = Clock::now() + limit;
		auto next = Clock::now();
		bool armed = false;
		while (!done()) {
			if (Clock::now() > deadline) return false;
			if (!armed && machines[0].netplay.Session().Running() && machines[1].netplay.Session().Running()) {
				link.Arm();
				armed = true;
			}
			while (Clock::now() < next) {
				link.Pump();
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
			}
			next += kTick;
			Tick();
		}
		return true;
	}
};

void AWholeMatchFinishesAlikeOnBothMachines() {
	Pair pair(2);
	CHECK(pair.RunUntil([&] { return !pair.results[0].empty() && !pair.results[1].empty(); }, std::chrono::seconds(60)));
	for (int side = 0; side < 2; ++side) {
		const sfxt::battle::BattleResult& r = pair.results[side].front();
		CHECK(pair.results[side].size() == 1);
		CHECK(r.confirmedInput >= r.stateFrame - 1); // taken on a confirmed frame only
		CHECK(pair.machines[side].netplay.Phase() == BattlePhase::Finished);
	}
	// The same result from the same frame (the confirmed input each machine had when it took it may differ).
	const sfxt::battle::BattleResult &r0 = pair.results[0].front(), &r1 = pair.results[1].front();
	CHECK(r0.stateFrame == r1.stateFrame && r0.winnerSide == r1.winnerSide);
	CHECK(r0.roundsWon[0] == r1.roundsWon[0] && r0.roundsWon[1] == r1.roundsWon[1]);
	// The outro steps on under the session.
	const int frame = pair.machines[0].netplay.Session().Frame();
	CHECK(pair.RunUntil([&] { return pair.machines[0].netplay.Session().Frame() >= frame + 120; }, std::chrono::seconds(20)));
	CHECK(pair.machines[0].netplay.Phase() == BattlePhase::Finished);
	// Every checkpoint both confirmed is equal.
	const auto a = pair.machines[0].netplay.Checkpoints(), b = pair.machines[1].netplay.Checkpoints();
	const std::size_t both = a.size() < b.size() ? a.size() : b.size();
	CHECK(both >= 20);
	for (std::size_t i = 0; i < both; ++i) CHECK(a[i] == b[i]);
	std::uint64_t rollbacks[2] = {};
	for (int side = 0; side < 2; ++side) {
		const auto& stats = pair.machines[side].netplay.Session().GetStats();
		rollbacks[side] = stats.rollbacks;
		CHECK(!pair.machines[side].netplay.Session().Failed());
		std::printf("P%d: %llu frames, %llu rollbacks (deepest %d), %zu checkpoints, result at %d (confirmed input %d), winner side %d\n",
		            side + 1, static_cast<unsigned long long>(stats.advanced), static_cast<unsigned long long>(stats.rollbacks),
		            stats.deepest, pair.machines[side].netplay.Checkpoints().size(), pair.results[side].front().stateFrame,
		            pair.results[side].front().confirmedInput, pair.results[side].front().winnerSide);
	}
	CHECK(rollbacks[0] + rollbacks[1] >= 20);
	// Left after its result: still a finished match, and the battle leaves alone.
	Flow::leaves.clear();
	pair.machines[0].netplay.Leave(LeaveReason::Aborted);
	CHECK(pair.machines[0].netplay.Phase() == BattlePhase::Alone);
	CHECK(Flow::leaves == std::vector<LeaveReason>{LeaveReason::Aborted});
	for (Machine& m : pair.machines) m.Gone();
	for (Machine& m : pair.machines) {
		const std::optional<Ending> ending = m.netplay.TakeEnding();
		CHECK(ending && ending->kind == Ending::Kind::Finished && ending->sessionStarted);
	}
}

void AStateFailureLatchesAndTheBattleLeaves() {
	Pair pair(0);
	CHECK(pair.RunUntil([&] { return pair.machines[0].netplay.Phase() == BattlePhase::Running &&
	                                 pair.machines[0].netplay.Session().Frame() > 200; },
	                    std::chrono::seconds(30)));
	// From now on machine 0's input director forgets every frame its ring held, each tick: the next rollback cannot be
	// served.
	auto& key = *reinterpret_cast<sfxt::game::GameMementoKey*>(pair.machines[0].battle.InputDetail() + 0x2012C);
	const auto forget = [&key] {
		for (std::uint32_t i = 0; i < key.capacity; ++i) key.metadata[i].lo = key.metadata[i].hi = 0xFFFFFFFF;
	};
	Flow::leaves.clear();
	CHECK(pair.RunUntil([&] { forget(); return pair.machines[0].netplay.Phase() == BattlePhase::Alone; }, std::chrono::seconds(20)));
	const std::string reason(pair.machines[0].netplay.Session().FailureReason());
	std::printf("P1's session failed: %s\n", reason.c_str());
	CHECK(pair.machines[0].netplay.Session().GetFailure() == sfxt::netplay::RollbackSession::Failure::StateLost);
	CHECK(Flow::leaves == std::vector<LeaveReason>{LeaveReason::Aborted});
	CHECK(!pair.machines[0].battle.Game().Bound());
	const int updates = pair.machines[0].battle.updates;
	pair.machines[0].Update(); // alone: the game's own update
	CHECK_EQ(pair.machines[0].battle.updates, updates + 1);
	for (Machine& m : pair.machines) m.Gone();
	const std::optional<Ending> ending = pair.machines[0].netplay.TakeEnding();
	CHECK(ending && ending->kind == Ending::Kind::Failed && ending->sessionStarted);
	// The failure stays readable after the match (why it ended), and the next match armed reads none of it: the room's
	// link notes poll the session from the arming on, before its own session starts.
	CHECK(pair.machines[0].netplay.Session().Failed());
	CHECK(pair.machines[0].netplay.Arm(kSeed));
	CHECK(pair.machines[0].netplay.Session().GetFailure() == sfxt::netplay::RollbackSession::Failure::None);
	CHECK(pair.machines[0].netplay.Session().FailureReason().empty());
}

} // namespace

int main(int argc, char** argv) {
	CHECK(argc <= 2);
	const char* which = argc == 2 ? argv[1] : "phases";
	WSADATA winsock{};
	CHECK(WSAStartup(MAKEWORD(2, 2), &winsock) == 0);
	timeBeginPeriod(1);
	ggpo_set_assert_handler(OnGgpoAssertion);
	if (!std::strcmp(which, "phases")) {
		ArmingBeforeTheBattleExistsHoldsItsFirstFrame();
		AMatchDroppedBeforeItsBattleIsNotPlayed();
		APlanWithNoRealSideIsRefused();
		APeerThatNeverSynchronisesHoldsTheBattleUntilItIsLeft();
		ABattleHeldForAMatchThatIsGoneLeaves();
	} else if (!std::strcmp(which, "match")) {
		AWholeMatchFinishesAlikeOnBothMachines();
	} else if (!std::strcmp(which, "failure")) {
		AStateFailureLatchesAndTheBattleLeaves();
	} else {
		CHECK(!"unknown case");
	}
	timeEndPeriod(1);
	WSACleanup();
	std::printf("netplay battle %s: passed\n", which);
	return 0;
}
