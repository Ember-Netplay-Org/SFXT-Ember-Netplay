// NetplayBattle (src/battle/NetplayBattle.hxx) over the fake SFxT battle (FakeSfxt.hxx): its phases as the room's side
// drives them, with the match flow a test's own (which battle is launched, which leaves were asked for). The two-machine
// cases run two NetplayBattles over two fake battles through an impaired loopback link (real GGPO), each stepped by the
// game's update through the hooks as the game does, and polled at its frame end. Cases, by argument:
//   phases    (no argument) arming before the battle exists, the battle appearing and held, a peer that never synchronises, leaving
//             in each phase before the session runs, a held battle whose match is gone (no GGPO peer needed)
//   match     a whole match at delay 2: the same result on both, taken on a confirmed frame only; every checkpoint
//             equal; the outro steps on; leaving after the result keeps it a finished match
//   failure   a state failure on one machine (its input ring wiped mid-match): its session fails, the battle leaves alone
//   replay    a whole match recorded on P1 as it is played (docs/design/EMBER_REPLAYS.md), then played again on a third
//             machine with no peer (netplay::ReplaySeat): every checkpoint equal frame for frame, the same result, the
//             battle leaves once the file's last frame is played; the file cut short (a crash while it was written)
//             plays to its cut and stops there; the whole file stopped by the player a third of the way in leaves on
//             LeaveReason::ReplayStopped at that frame, alike up to there, and ends left; played with either side's
//             inputs late (netplay::ReplaySeat::late: GGPO's guesses and rollbacks), every checkpoint is still equal

#include <winsock2.h>
#include <windows.h>
#include <mmsystem.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

#include "FakeSfxt.hxx"
#include "ImpairedLink.hxx"
#include "battle/NetplayBattle.hxx"
#include "battle/ReplayRecorder.hxx"
#include "game/battle/TeamGauge.hxx"
#include "test_support.hxx"

using namespace sfxt_test;
using sfxt::battle::BattlePhase;
using sfxt::battle::Ending;
using sfxt::battle::MatchFlow;
using sfxt::battle::NetplayBattle;
using sfxt::netplay::Checkpoint;
using sfxt::netplay::FighterSeat;
using sfxt::game::LeaveAnswer;
using sfxt::game::LeaveReason;
using sfxt::game::Lineup;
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
	// The room's install asks whether this game can go on in place before any battle is bound: the row is the process's
	// address table, not the battle's System (which is null there), so the answer must be yes.
	CHECK(m.netplay.RestartAvailable());
	CHECK(m.netplay.Arm(kSeed));
	CHECK(!m.netplay.Arm(kSeed)); // one match at a time
	std::string why;
	CHECK(!m.netplay.StartSession({}, &why, Lineup::Singles)); // no battle waits for it yet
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

void TeamPadsAndPracticeMeter() {
	using sfxt::battle::DirectorSlots;
	using sfxt::game::kNoSlot;
	using namespace sfxt::game::gauge;
	CHECK_EQ(Full(0), 3 * kBar);
	CHECK_EQ(Full(2 * kBar), 2 * kBar);
	CHECK_EQ(Full(4 * kBar), 3 * kBar);
	const auto singles = DirectorSlots::RoomSeats(Lineup::Singles);
	const auto trio = DirectorSlots::RoomSeats(Lineup::DuoVsSolo);
	const auto practice = DirectorSlots::RoomSeats(Lineup::CoopTraining);
	const auto pairs = DirectorSlots::RoomSeats(Lineup::Tag);
	const auto badLineup = static_cast<Lineup>(99);
	const auto invalid = DirectorSlots::RoomSeats(badLineup);
	CHECK((singles.slotOf == std::array<std::uint8_t, 4>{0, 1, kNoSlot, kNoSlot}));
	CHECK((practice.slotOf == std::array<std::uint8_t, 4>{0, 1, kNoSlot, kNoSlot}));
	CHECK((trio.slotOf == std::array<std::uint8_t, 4>{0, 2, 1, kNoSlot}));
	CHECK((pairs.slotOf == std::array<std::uint8_t, 4>{0, 2, 1, 3}));
	CHECK((invalid.slotOf == std::array<std::uint8_t, 4>{kNoSlot, kNoSlot, kNoSlot, kNoSlot}));
	CHECK(!trio.Seats(Lineup::DuoVsSolo, 2));
	CHECK(!practice.Seats(Lineup::CoopTraining, 3));
	CHECK((!DirectorSlots{{0, 2, kNoSlot, kNoSlot}}.Seats(Lineup::CoopTraining, 2))); // dummy slot 2 cannot be owned
	CHECK(!singles.Seats(Lineup::DuoVsSolo, 3));
	CHECK(!trio.Seats(Lineup::Tag, 4));
	CHECK(!invalid.Seats(badLineup, 2) && !DirectorSlots::Identity().Seats(badLineup, 2));
	sfxt::netplay::FrameInputs inputs;
	inputs.machines = 4;
	inputs.machine[0].pad[0] = 1;
	inputs.machine[1].pad[0] = 2;
	inputs.machine[2].pad[0] = 4;
	inputs.machine[3].pad[0] = 8;
	const auto four = SlotPadsOf(inputs, pairs);
	CHECK(four[0] == 1 && four[1] == 4 && four[2] == 2 && four[3] == 8);
	inputs.machines = 3;
	const auto vs = SlotPadsOf(inputs, trio);
	CHECK(vs[0] == 1 && vs[1] == 4 && vs[2] == 2 && vs[3] == 0);
	inputs.machines = 2; // stale seat 2/3 must never drive the dummy
	const auto drill = SlotPadsOf(inputs, practice);
	CHECK(drill[0] == 1 && drill[1] == 2 && drill[2] == 0 && drill[3] == 0);
	const auto labDrill = SlotPadsOf(inputs, DirectorSlots::Identity());
	CHECK(labDrill[0] == 1 && labDrill[1] == 2 && labDrill[2] == 0 && labDrill[3] == 0);
	const auto none = SlotPadsOf(inputs, invalid);
	CHECK(none[0] == 0 && none[1] == 0 && none[2] == 0 && none[3] == 0);
}

// A seat whose player is not among its machines, or whose machines are outside 2 to 4, is refused before anything indexes
// GGPO's players or the pads by it; the battle still waits.
void APlanWithNoRealSideIsRefused() {
	Machine m;
	CHECK(m.netplay.Arm(kSeed));
	m.Launch();
	FighterSeat plan;
	plan.player = 2;
	std::string why;
	CHECK(!m.netplay.StartSession(plan, &why, Lineup::Singles));
	CHECK(why.find("as player 3 of 2") != std::string::npos);
	plan.player = 0;
	CHECK(!m.netplay.StartSession(plan, &why, Lineup::DuoVsSolo));
	CHECK(why.find("launch lineup") != std::string::npos);
	plan.machines = 3;
	CHECK(!m.netplay.StartSession(plan, &why, Lineup::CoopTraining));
	CHECK(why.find("launch lineup") != std::string::npos);
	plan.machines = 5;
	CHECK(!m.netplay.StartSession(plan, &why, Lineup::Tag));
	CHECK(why.find("launch lineup") != std::string::npos);
	plan.machines = 2;
	CHECK(!m.netplay.StartSession(plan, &why, static_cast<Lineup>(99)));
	CHECK(why.find("launch lineup") != std::string::npos);
	CHECK(m.netplay.Phase() == BattlePhase::Loaded);
	m.netplay.Leave(LeaveReason::Aborted);
	m.Gone();
}

void APeerThatNeverSynchronisesHoldsTheBattleUntilItIsLeft() {
	Machine m;
	CHECK(m.netplay.Arm(kSeed));
	m.Launch();
	ImpairedLink nobody({0, 0, 0}); // its relay answers nothing: no peer behind it
	FighterSeat plan;
	plan.player = 1;
	plan.localPort = nobody.PeerPort(1);
	plan.peers[0] = {"127.0.0.1", nobody.PeerPort(0)};
	std::string why;
	CHECK(m.netplay.StartSession(plan, &why, Lineup::Singles));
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
	FighterSeat plan;
	plan.player = 0;
	plan.localPort = nobody.PeerPort(0);
	plan.peers[1] = {"127.0.0.1", nobody.PeerPort(1)};
	std::string why;
	CHECK(m.netplay.StartSession(plan, &why, Lineup::Singles));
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
			FighterSeat plan;
			plan.player = side;
			plan.inputDelay = delay;
			plan.localPort = link.PeerPort(side);
			plan.peers[static_cast<std::size_t>(1 - side)] = {"127.0.0.1", link.RelayPort()};
			std::string why;
			CHECK(m.netplay.StartSession(plan, &why, Lineup::Singles));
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
			while (const auto event = machines[side].netplay.TakeEvent())
				if (const auto* result = std::get_if<sfxt::battle::BattleResult>(&*event)) results[side].push_back(*result);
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


// A WIN is held by its frames' decision alone, a replay's as a room match's: a replay's frames carry the decision they
// played, and a room match's frames that no two words hold leave the WIN as it did before a rematch existed. No room
// result reaches the hold (it is a wall-clock event, taken on different frames on the two machines).
void AWinIsHeldByItsFramesAlone() {
	Machine replay("replay");
	CHECK(replay.netplay.Arm(kSeed));
	replay.Launch();
	// The file's frames carry the decision a recorded WIN played: both machines on the prompt.
	std::vector<sfxt::netplay::FrameRecord> frames(4);
	for (sfxt::netplay::FrameRecord& frame : frames) frame.decisions.rematch = sf4e::rematch::Win::Hold;
	std::string why;
	CHECK(replay.netplay.StartSession(sfxt::netplay::ReplaySeat{std::move(frames)}, &why, Lineup::Singles));
	replay.Update(); // frame 0: the record's decision is the frame's
	CHECK(replay.netplay.HoldsWin());
	replay.netplay.Leave(LeaveReason::ReplayStopped);
	replay.Update();
	replay.Gone();

	Machine room("synctest");
	CHECK(room.netplay.Arm(kSeed));
	room.Launch();
	CHECK(room.netplay.StartSession(sfxt::netplay::SyncTestSeat{1}, &why, Lineup::Singles));
	room.Update();
	CHECK(!room.netplay.HoldsWin()); // no words on the prompt: the WIN is the game's to run
	room.netplay.Leave(LeaveReason::Aborted);
	room.Update();
	room.Gone();
}

// The replay's header as RoomBattle's recording writes it: the launch both machines made (the seed in it), the copy.
sfxt::replay::Header ReplayHeader() {
	sfxt::replay::Header header;
	header.product = "SFxT Ember";
	header.version = "test";
	header.copy = {"build", "exe", "data", "battle"};
	const auto fighter = [](const char* code) {
		sfxt::game::LaunchFighter f;
		f.code = {code[0], code[1], code[2], '\0'};
		return f;
	};
	header.launch.teams[0] = {fighter("RYU"), fighter("KEN")};
	header.launch.teams[1] = {fighter("KAZ"), fighter("NIN")};
	header.launch.stage = {'U', 'W', 'Z', '\0'};
	header.launch.seed = kSeed;
	return header;
}

// A whole match on the pair at delay 2, recorded on P1 as RoomBattle's recording does (its InputHistory followed every
// tick), with the outro after its result; the file's bytes.
std::string RecordAMatch() {
	Pair pair(2);
	std::string bytes;
	sfxt::battle::ReplayRecorder recorder;
	CHECK(recorder.Begin(ReplayHeader(), [&bytes](std::string_view record) { bytes.append(record); return true; }));
	recorder.Session({0, 2, {"player1", "player2"}});
	const NetplayBattle& p1 = pair.machines[0].netplay;
	int outroEnd = -1;
	CHECK(pair.RunUntil([&] {
		recorder.Follow(p1.Session().Inputs(), p1.Checkpoints());
		if (outroEnd < 0 && !pair.results[0].empty()) {
			const sfxt::battle::BattleResult& r = pair.results[0].front();
			recorder.Result({r.stateFrame, r.confirmedInput, r.winnerSide, {r.roundsWon[0], r.roundsWon[1]}});
			outroEnd = p1.Session().Frame() + 120;
		}
		return outroEnd >= 0 && p1.Session().Frame() >= outroEnd;
	}, std::chrono::seconds(60)));
	recorder.Finish({sfxt::replay::EndKind::Finished, {}}, p1.Checkpoints());
	CHECK(recorder.Lost().empty());
	for (Machine& m : pair.machines) {
		m.netplay.Leave(LeaveReason::Aborted);
		m.Gone();
	}
	return bytes;
}

struct Playback {
	std::vector<Checkpoint> checkpoints;
	std::vector<sfxt::battle::BattleResult> games; // the game results, in order (a battle that went on has several)
	std::optional<Ending> ending;
	int frames = 0;           // the session's frame when the battle left
	std::uint64_t rollbacks = 0; // the session's loads (a late side's)
};

// `replay` played on a fresh machine as ember/ReplayPlayback plays it: armed on its seed, its battle launched, the
// session started on a ReplaySeat; stepped until the battle leaves, at the file's end or, with `stopAt`, once the
// session reaches that frame, where the player stops watching (ReplayPlayback::Stop). Its controller holds buttons the
// whole time: a replay plays the recorded inputs only. `late`: one side's inputs come late (ReplaySeat::late).
Playback PlayBack(const sfxt::replay::Replay& replay, std::optional<int> stopAt = std::nullopt, sfxt::netplay::LateSide late = {}) {
	Machine m("replay");
	CHECK(m.netplay.Arm(replay.header.launch.seed));
	m.Launch();
	std::string why;
	CHECK(m.netplay.StartSession(sfxt::netplay::ReplaySeat{replay.frames, late}, &why, Lineup::Singles));
	CHECK(m.netplay.Session().Running());
	Flow::leaves.clear();
	Playback played;
	const auto deadline = Clock::now() + std::chrono::seconds(60);
	while (m.netplay.Phase() != BattlePhase::Alone) {
		CHECK(Clock::now() < deadline);
		m.battle.hardware = {};
		m.battle.hardware[NetplayBattle::kLocalPadSlot] = static_cast<std::uint16_t>(kForward | kPunch);
		m.Update();
		m.netplay.BeforeLimiter();
		// One result per game; a recording that went on in place has several.
		while (const auto event = m.netplay.TakeEvent())
			if (const auto* result = std::get_if<sfxt::battle::BattleResult>(&*event)) played.games.push_back(*result);
		if (stopAt && m.netplay.Session().Frame() >= *stopAt) m.netplay.Leave(LeaveReason::ReplayStopped);
	}
	CHECK(Flow::leaves == std::vector<LeaveReason>{stopAt ? LeaveReason::ReplayStopped : LeaveReason::ReplayEnded});
	CHECK(!m.netplay.Session().Failed());
	played.frames = m.netplay.Session().Frame();
	played.rollbacks = m.netplay.Session().GetStats().rollbacks;
	played.checkpoints.assign(m.netplay.Checkpoints().begin(), m.netplay.Checkpoints().end());
	m.Update(); // alone: the game's own update
	m.Gone();
	played.ending = m.netplay.TakeEnding();
	return played;
}

// The checkpoints both confirmed (up to the earlier of their last frames) are the same, frame for frame; the playback
// confirmed all of the recording's but the last at most (the file's last frame's, which only its next frame confirms).
void CheckSameCheckpoints(const std::vector<Checkpoint>& recorded, const std::vector<Checkpoint>& played) {
	CHECK(!recorded.empty() && !played.empty());
	const int common = (std::min)(recorded.back().frame, played.back().frame);
	const auto upTo = [common](const std::vector<Checkpoint>& all) {
		std::vector<Checkpoint> some;
		for (const Checkpoint& c : all)
			if (c.frame <= common) some.push_back(c);
		return some;
	};
	const std::vector<Checkpoint> a = upTo(recorded), b = upTo(played);
	CHECK(a == b);
	CHECK(a.size() + 1 >= recorded.size());
}

// A paused viewer can step back through a confirmed checkpoint without entering Versus again.
void RewindInBattle(const sfxt::replay::Replay& replay) {
	Machine m("rewind");
	CHECK(m.netplay.Arm(replay.header.launch.seed));
	m.Launch();
	std::string why;
	CHECK(m.netplay.StartSession(sfxt::netplay::ReplaySeat{replay.frames}, &why, Lineup::Singles));
	const auto& session = m.netplay.Session();
	Flow::leaves.clear();
	for (int i = 0; i < 304; ++i) m.Update();
	CHECK_EQ(session.Frame(), 304);
	const std::vector<Checkpoint> original(m.netplay.Checkpoints().begin(), m.netplay.Checkpoints().end());
	CHECK(m.netplay.RestoreReplay(298) == NetplayBattle::Restore::Loaded);
	CHECK_EQ(session.Frame(), 298);
	CHECK_EQ(session.LastConfirmedFrame(), 297);
	CHECK(!session.Inputs().At(298));
	for (int i = 0; i < 6; ++i) m.Update();
	CHECK_EQ(session.Frame(), 304);
	CHECK(session.Inputs().Refused() == 0);
	CHECK(session.Inputs().At(303) && *session.Inputs().At(303) == replay.frames[303]);
	CheckSameCheckpoints(original, std::vector<Checkpoint>(m.netplay.Checkpoints().begin(), m.netplay.Checkpoints().end()));
	CHECK(Flow::leaves.empty());
	m.netplay.Leave(LeaveReason::ReplayStopped);
	m.Update();
	m.Gone();
}

void AMatchPlayedAgainReachesItsRecordedStates() {
	const std::string bytes = RecordAMatch();
	sfxt::replay::Replay full;
	std::string why;
	CHECK(sfxt::replay::Decode(bytes, &full, &why));
	CHECK(full.stopped.empty() && !sfxt::replay::EndedEarly(full) && !full.games.empty() && full.session);
	const sfxt::replay::Result& recordedResult = full.games.back();
	CHECK(full.frames.size() > static_cast<std::size_t>(recordedResult.stateFrame));
	CHECK(full.checkpoints.size() >= 20);
	RewindInBattle(full);
	const Playback played = PlayBack(full);
	CHECK_EQ(played.frames, static_cast<int>(full.frames.size()));
	CheckSameCheckpoints(full.checkpoints, played.checkpoints);
	CHECK(!played.games.empty());
	CHECK(played.games.back().stateFrame == recordedResult.stateFrame && played.games.back().winnerSide == recordedResult.winnerSide);
	CHECK(played.games.back().roundsWon[0] == recordedResult.roundsWon[0] && played.games.back().roundsWon[1] == recordedResult.roundsWon[1]);
	CHECK(played.ending && played.ending->kind == Ending::Kind::Finished && played.ending->sessionStarted);
	std::printf("replay: %zu frames, %zu checkpoints, %zu game(s), last result at %d; played %zu checkpoints alike\n", full.frames.size(),
	            full.checkpoints.size(), full.games.size(), recordedResult.stateFrame, played.checkpoints.size());
	CHECK(played.rollbacks == 0);

	// Either side's inputs late by GGPO's whole window or less: the guesses its presses contradict are loaded and played
	// again, and every checkpoint, the result and the ending are the recording's.
	for (const sfxt::netplay::LateSide late : {sfxt::netplay::LateSide{1, 3}, sfxt::netplay::LateSide{0, 8}}) {
		const Playback rolled = PlayBack(full, std::nullopt, late);
		CHECK_EQ(rolled.frames, static_cast<int>(full.frames.size()));
		CHECK(rolled.rollbacks > 0);
		CheckSameCheckpoints(full.checkpoints, rolled.checkpoints);
		CHECK(rolled.games.size() == played.games.size());
		CHECK(rolled.ending && rolled.ending->kind == Ending::Kind::Finished);
		std::printf("replay with P%d %d frame(s) late: %llu rollbacks, %zu checkpoints alike\n", late.side + 1, late.frames,
		            static_cast<unsigned long long>(rolled.rollbacks), rolled.checkpoints.size());
	}

	// Cut where half its frames are read (the file's shortest such prefix: a game that stopped while writing it): it
	// reads ended early and plays to its cut, alike up to there, and stops.
	const auto framesIn = [&bytes](std::size_t length) {
		sfxt::replay::Replay cut;
		std::string error;
		return sfxt::replay::Decode(std::string_view(bytes).substr(0, length), &cut, &error) ? cut.frames.size() : std::size_t{0};
	};
	std::size_t low = 0, high = bytes.size();
	while (low < high) {
		const std::size_t mid = low + (high - low) / 2;
		if (framesIn(mid) >= full.frames.size() / 2) high = mid;
		else low = mid + 1;
	}
	sfxt::replay::Replay cut;
	CHECK(sfxt::replay::Decode(std::string_view(bytes).substr(0, low), &cut, &why));
	CHECK(sfxt::replay::EndedEarly(cut) && !cut.end);
	CHECK(!cut.frames.empty() && cut.frames.size() < full.frames.size());
	const Playback partial = PlayBack(cut);
	CHECK_EQ(partial.frames, static_cast<int>(cut.frames.size()));
	CheckSameCheckpoints(cut.checkpoints, partial.checkpoints);
	const bool resultBeforeTheCut = recordedResult.stateFrame < static_cast<int>(cut.frames.size());
	CHECK(!partial.games.empty() == resultBeforeTheCut);
	CHECK(partial.ending && partial.ending->kind == (resultBeforeTheCut ? Ending::Kind::Finished : Ending::Kind::Left));
	std::printf("replay cut at byte %zu of %zu: %zu frames played, %zu checkpoints alike\n", low, bytes.size(), cut.frames.size(),
	            partial.checkpoints.size());

	// Stopped a third of the way in, before the result: the battle leaves on the player's stop at that frame, alike with
	// the recording's checkpoints before it, with no failure and no result, and the match ends left.
	const int stopAt = static_cast<int>(full.frames.size() / 3);
	CHECK(stopAt < recordedResult.stateFrame);
	const Playback stopped = PlayBack(full, stopAt);
	CHECK_EQ(stopped.frames, stopAt);
	std::vector<Checkpoint> beforeTheStop;
	for (const Checkpoint& c : full.checkpoints)
		if (c.frame < stopAt) beforeTheStop.push_back(c);
	CheckSameCheckpoints(beforeTheStop, stopped.checkpoints);
	CHECK(stopped.games.empty());
	CHECK(stopped.ending && stopped.ending->kind == Ending::Kind::Left && stopped.ending->sessionStarted);
	std::printf("replay stopped at frame %d of %zu: %zu checkpoints alike\n", stopAt, full.frames.size(), stopped.checkpoints.size());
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
		TeamPadsAndPracticeMeter();
		APeerThatNeverSynchronisesHoldsTheBattleUntilItIsLeft();
		ABattleHeldForAMatchThatIsGoneLeaves();
		AWinIsHeldByItsFramesAlone();
	} else if (!std::strcmp(which, "match")) {
		AWholeMatchFinishesAlikeOnBothMachines();
	} else if (!std::strcmp(which, "failure")) {
		AStateFailureLatchesAndTheBattleLeaves();
	} else if (!std::strcmp(which, "replay")) {
		AMatchPlayedAgainReachesItsRecordedStates();
	} else {
		CHECK(!"unknown case");
	}
	timeEndPeriod(1);
	WSACleanup();
	std::printf("netplay battle %s: passed\n", which);
	return 0;
}
