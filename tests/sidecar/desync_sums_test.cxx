// The N-way `sum` exchange (TEST_PLAN §3.5): a checkpoint is final kFinalLag frames on, compared with every peer's sum
// whichever comes first, the first mismatch is reported once per battle, sums of an old battle are ignored, a peer
// that runs ahead keeps its sums, and a member that leaves mid-battle blocks nobody.
#include "net/DesyncSums.hxx"
#include "test_support.hxx"

#include <vector>

using namespace sfxt::net;

namespace {

const SumKey kBattle{0, 1};

void FinalAfterTheLag() {
	DesyncSums sums;
	sums.Begin(kBattle);
	sums.Record(10, 0xAAAA);
	CHECK(sums.Finalize(21).empty());
	const std::vector<SumLine> lines = sums.Finalize(22);
	CHECK_EQ(lines.size(), size_t{1});
	CHECK(lines[0] == (SumLine{kBattle, 10, 0xAAAA}));
	CHECK(sums.Finalize(40).empty()); // once
	CHECK_EQ(sums.Finals(), 1);
}

void ResimulationOverwritesUntilFinal() {
	DesyncSums sums;
	sums.Begin(kBattle);
	sums.Record(10, 1);
	sums.Record(10, 2); // a rollback saved it again
	CHECK_EQ(sums.Finalize(22).at(0).checksum, 2u);
	sums.Record(10, 3); // after final: no rollback reaches it, so it is not touched
	sums.OnPeerSum(1, {kBattle, 10, 2});
	CHECK(!sums.TakeMismatch());
}

void SeveralCheckpointsFinalInOrder() {
	DesyncSums sums;
	sums.Begin(kBattle);
	for (uint32_t f = 0; f <= 50; f += 10) sums.Record(f, f);
	const std::vector<SumLine> lines = sums.Finalize(42);
	CHECK_EQ(lines.size(), size_t{4}); // 0, 10, 20, 30
	for (size_t i = 0; i < lines.size(); ++i) CHECK_EQ(lines[i].frame, static_cast<uint32_t>(i * 10));
	CHECK_EQ(sums.Finalize(62).size(), size_t{2});
}

void EarlyFramesDoNotUnderflow() {
	DesyncSums sums;
	sums.Begin(kBattle);
	sums.Record(0, 5);
	CHECK(sums.Finalize(11).empty());
	CHECK_EQ(sums.Finalize(12).size(), size_t{1});
}

void PeerSumBeforeOursIsComparedAtFinal() {
	DesyncSums sums;
	sums.Begin(kBattle);
	sums.Record(10, 0x10);
	sums.OnPeerSum(1, {kBattle, 10, 0x11});
	CHECK(!sums.TakeMismatch());
	sums.Finalize(22);
	const auto m = sums.TakeMismatch();
	CHECK(m.has_value());
	CHECK(m->key == kBattle);
	CHECK_EQ(m->frame, 10u);
	CHECK_EQ(m->mine, 0x10u);
	CHECK_EQ(m->theirs, 0x11u);
	CHECK_EQ(m->seat, 1);
	CHECK(!sums.TakeMismatch()); // reported once
	CHECK_EQ(sums.DesyncFrame().value_or(0), 10u);
	CHECK_EQ(sums.WaitingPeerSums(), size_t{0});
}

void PeerSumAfterOursIsComparedAtOnce() {
	DesyncSums sums;
	sums.Begin(kBattle);
	sums.Record(10, 0x10);
	sums.Finalize(22);
	sums.OnPeerSum(2, {kBattle, 10, 0x10});
	CHECK(!sums.TakeMismatch());
	sums.OnPeerSum(3, {kBattle, 10, 0x99});
	const auto m = sums.TakeMismatch();
	CHECK(m && m->seat == 3);
}

void ComparedWithEveryPeer() {
	// Three peers (two fighters and a spectator) agree at frame 10; at frame 20 seat 2 differs, then seat 3 too: one
	// report, for the first.
	DesyncSums sums;
	sums.Begin(kBattle);
	sums.Record(10, 1);
	sums.Record(20, 2);
	for (int seat : {1, 2, 3}) sums.OnPeerSum(seat, {kBattle, 10, 1});
	sums.OnPeerSum(1, {kBattle, 20, 2});
	sums.OnPeerSum(2, {kBattle, 20, 7});
	sums.OnPeerSum(3, {kBattle, 20, 8});
	sums.Finalize(40);
	const auto m = sums.TakeMismatch();
	CHECK(m && m->seat == 2 && m->frame == 20 && m->theirs == 7);
	CHECK(!sums.TakeMismatch());
	sums.Record(30, 3);
	sums.Finalize(50);
	sums.OnPeerSum(1, {kBattle, 30, 4}); // a later mismatch in the same battle only moves nothing
	CHECK(!sums.TakeMismatch());
	CHECK_EQ(sums.DesyncFrame().value_or(0), 20u);
}

void OncePerBattle() {
	DesyncSums sums;
	sums.Begin(kBattle);
	sums.Record(10, 1);
	sums.Finalize(22);
	sums.OnPeerSum(1, {kBattle, 10, 2});
	CHECK(sums.TakeMismatch());
	sums.End();
	const SumKey next{0, 2};
	sums.Begin(next);
	CHECK(!sums.DesyncFrame());
	sums.Record(10, 1);
	sums.Finalize(22);
	sums.OnPeerSum(1, {next, 10, 2});
	const auto m = sums.TakeMismatch();
	CHECK(m && m->key == next);
}

void OldBattleSumsIgnored() {
	DesyncSums sums;
	sums.Begin(kBattle);
	sums.End();
	sums.Begin({0, 2});
	sums.Record(10, 1);
	sums.OnPeerSum(1, {kBattle, 10, 9}); // a late line from battle 1
	CHECK_EQ(sums.WaitingPeerSums(), size_t{0});
	sums.Finalize(22);
	CHECK(!sums.TakeMismatch());
	// After End, the battle just left is old too.
	sums.End();
	sums.OnPeerSum(1, {{0, 2}, 20, 9});
	CHECK_EQ(sums.WaitingPeerSums(), size_t{0});
}

void PeerAheadKeepsItsSums() {
	// Seat 1 already plays battle 2 (hosted by seat 4) while this member is still in battle 1.
	DesyncSums sums;
	sums.Begin(kBattle);
	const SumKey next{4, 7};
	sums.OnPeerSum(1, {next, 10, 0x55});
	CHECK_EQ(sums.WaitingPeerSums(), size_t{1});
	sums.End();
	sums.Begin(next);
	sums.Record(10, 0x56);
	sums.Finalize(22);
	const auto m = sums.TakeMismatch();
	CHECK(m && m->key == next && m->theirs == 0x55u);
}

void BeginDropsWaitingSumsOfLeftBattles() {
	DesyncSums sums;
	sums.Begin(kBattle);
	sums.Record(10, 1);
	sums.OnPeerSum(1, {kBattle, 10, 1}); // waiting: ours is not final
	sums.OnPeerSum(1, {kBattle, 990, 1}); // a frame this member never checkpoints
	CHECK_EQ(sums.WaitingPeerSums(), size_t{2});
	sums.End();
	sums.Begin({0, 2});
	CHECK_EQ(sums.WaitingPeerSums(), size_t{0});
}

void LeaverBlocksNobody() {
	// Seat 3 leaves mid-battle with sums still waiting; seat 2's comparisons go on, and its mismatch is still found.
	DesyncSums sums;
	sums.Begin(kBattle);
	sums.Record(10, 1);
	sums.Record(20, 2);
	sums.OnPeerSum(3, {kBattle, 10, 1});
	sums.OnPeerSum(3, {kBattle, 20, 2});
	sums.OnPeerSum(2, {kBattle, 10, 1});
	sums.ForgetPeer(3);
	CHECK_EQ(sums.WaitingPeerSums(), size_t{1});
	CHECK_EQ(sums.Finalize(32).size(), size_t{2});
	CHECK(!sums.TakeMismatch());
	sums.OnPeerSum(2, {kBattle, 20, 5});
	const auto m = sums.TakeMismatch();
	CHECK(m && m->seat == 2 && m->frame == 20);
}

void WaitingSumsAreBounded() {
	DesyncSums sums;
	sums.Begin(kBattle);
	for (uint32_t f = 0; f < 1000; ++f) sums.OnPeerSum(1, {kBattle, f, f});
	CHECK_EQ(sums.WaitingPeerSums(), DesyncSums::kMaxWaitingPeerSums);
	sums.OnPeerSum(-1, {kBattle, 0, 0});
	sums.OnPeerSum(kMaxSeats, {kBattle, 0, 0});
	CHECK_EQ(sums.WaitingPeerSums(), DesyncSums::kMaxWaitingPeerSums);
}

void KeptFinalsAreBounded() {
	// A long battle: the oldest finals are let go, and a peer sum that late is kept waiting, never compared wrongly.
	DesyncSums sums;
	sums.Begin(kBattle);
	const uint32_t count = static_cast<uint32_t>(DesyncSums::kMaxKeptFinals) + 100;
	for (uint32_t i = 0; i < count; ++i) sums.Record(i * 10, i);
	CHECK_EQ(sums.Finalize(count * 10 + kFinalLag).size(), static_cast<size_t>(count));
	CHECK_EQ(sums.Finals(), static_cast<int>(count));
	sums.OnPeerSum(1, {kBattle, 0, 12345}); // frame 0's final is gone
	CHECK(!sums.TakeMismatch());
	sums.OnPeerSum(1, {kBattle, (count - 1) * 10, 12345}); // the newest is kept
	CHECK(sums.TakeMismatch());
}

void NothingBeforeBegin() {
	DesyncSums sums;
	sums.Record(10, 1);
	CHECK(sums.Finalize(100).empty());
	CHECK_EQ(sums.Finals(), 0);
}

} // namespace

int main() {
	FinalAfterTheLag();
	ResimulationOverwritesUntilFinal();
	SeveralCheckpointsFinalInOrder();
	EarlyFramesDoNotUnderflow();
	PeerSumBeforeOursIsComparedAtFinal();
	PeerSumAfterOursIsComparedAtOnce();
	ComparedWithEveryPeer();
	OncePerBattle();
	OldBattleSumsIgnored();
	PeerAheadKeepsItsSums();
	BeginDropsWaitingSumsOfLeftBattles();
	LeaverBlocksNobody();
	WaitingSumsAreBounded();
	KeptFinalsAreBounded();
	NothingBeforeBegin();
	return 0;
}
