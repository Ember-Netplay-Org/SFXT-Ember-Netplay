// CheckpointLog (src/netplay): which saves are checkpoints, how a rollback's
// new save of one replaces its hash and part sums, and that one is published
// only once GGPO has confirmed it, in frame order. CompareParts
// (CheckpointParts.hxx): which parts of two machines' checkpoints differ, and
// when they cannot be compared.

#include "netplay/CheckpointLog.hxx"

#include "test_support.hxx"

#include <cstdio>
#include <initializer_list>
#include <vector>

using sfxt::netplay::Checkpoint;
using sfxt::netplay::CheckpointHash;
using sfxt::netplay::CheckpointLog;
using sfxt::netplay::CompareParts;
using sfxt::netplay::HashedCheckpoint;
using sfxt::netplay::PartSums;
using sfxt::netplay::PartsCompared;

namespace {

// Every 30th GGPO state frame, never frame 0 (the state before any input).
void KeepsEveryThirtiethFrame()
{
	CheckpointLog log;
	CHECK(!log.Wants(0));
	CHECK(!log.Wants(29));
	CHECK(log.Wants(30));
	CHECK(!log.Wants(31));
	CHECK(log.Wants(3000));
}

// State frame 30 holds input 29: it is final once input 29 is confirmed, not before.
void PublishesOnlyConfirmedFrames()
{
	CheckpointLog log;
	log.Saved(30, {0xA});
	log.Confirm(28);
	CHECK(!log.Take());
	log.Confirm(29);
	const std::optional<HashedCheckpoint> taken = log.Take();
	CHECK(taken.has_value());
	CHECK(taken->checkpoint == (Checkpoint{30, 0xA}));
	CHECK(!log.Take());
	CHECK_EQ(log.Published(), 1u);
}

// A rollback saves the frame again with the real inputs: that hash is the one published.
void TheNewestSaveOfAFrameWins()
{
	CheckpointLog log;
	log.Saved(60, {0x1});
	log.Saved(60, {0x2});
	log.Confirm(100);
	CHECK(log.Take()->checkpoint == (Checkpoint{60, 0x2}));
	CHECK(!log.Take());
}

// However the saves came, checkpoints leave oldest first.
void PublishesInFrameOrder()
{
	CheckpointLog log;
	log.Saved(90, {0x9});
	log.Saved(60, {0x6});
	log.Confirm(95);
	CHECK_EQ(log.Take()->checkpoint.frame, 60);
	CHECK_EQ(log.Take()->checkpoint.frame, 90);
}

// A checkpoint whose frame was confirmed is never published twice, and a
// later one still waits for its own confirmation.
void ConfirmIsIdempotent()
{
	CheckpointLog log;
	log.Saved(30, {0x3});
	log.Confirm(40);
	log.Confirm(40);
	log.Saved(60, {0x6});
	log.Confirm(40);
	CHECK_EQ(log.Take()->checkpoint.frame, 30);
	CHECK(!log.Take());
	log.Confirm(59);
	CHECK_EQ(log.Take()->checkpoint.frame, 60);
}

// A verifier that stops taking loses the oldest, counted, never the newest.
void AFullOutboxDropsTheOldest()
{
	CheckpointLog log;
	const int count = CheckpointLog::kOutbox + 3;
	for (int i = 1; i <= count; ++i) {
		log.Saved(30 * i, {static_cast<std::uint64_t>(i)});
		log.Confirm(30 * i);
	}
	CHECK_EQ(log.Dropped(), 3u);
	CHECK_EQ(log.Take()->checkpoint.frame, 30 * 4);
	int left = 1;
	while (log.Take()) ++left;
	CHECK_EQ(left, CheckpointLog::kOutbox);
}

// More unconfirmed checkpoints than GGPO's window allows are counted, not stored.
void MorePendingThanTheWindowIsCounted()
{
	CheckpointLog log;
	for (int i = 1; i <= CheckpointLog::kPending + 1; ++i) log.Saved(30 * i, {1});
	CHECK_EQ(log.Dropped(), 1u);
}

PartSums Sums(std::initializer_list<std::uint32_t> sums)
{
	PartSums parts;
	for (const std::uint32_t sum : sums) parts.sums[parts.count++] = sum;
	return parts;
}

// A frame's part sums are the ones of its newest save, published with its hash.
void PartSumsTravelWithTheirSave()
{
	CheckpointLog log;
	log.Saved(30, CheckpointHash{0x1, Sums({1, 2, 3})});
	log.Saved(30, CheckpointHash{0x2, Sums({1, 5, 3})});
	log.Confirm(30);
	const std::optional<HashedCheckpoint> taken = log.Take();
	CHECK(taken && taken->checkpoint.hash == 0x2);
	CHECK(taken && taken->parts.count == 3 && taken->parts.sums[1] == 5);
}

// The parts two lists differ in, in part order; nothing to name when either side has no list or the lists are not the
// same list.
void ComparePartsNamesTheDifferingParts()
{
	using Outcome = PartsCompared::Outcome;
	const PartSums here = Sums({10, 20, 30, 40});
	const std::uint32_t same[] = {10, 20, 30, 40}, two[] = {10, 21, 30, 41}, shorter[] = {10, 20, 30};
	PartsCompared c = CompareParts(&here, same);
	CHECK(c.outcome == Outcome::Compared && c.differing.empty());
	c = CompareParts(&here, two);
	CHECK(c.outcome == Outcome::Compared && c.differing == std::vector<std::size_t>({1, 3}));
	CHECK(CompareParts(&here, shorter).outcome == Outcome::OtherLists);
	CHECK(CompareParts(&here, {}).outcome == Outcome::NoneThere);
	CHECK(CompareParts(nullptr, two).outcome == Outcome::NoneHere);
	const PartSums none;
	CHECK(CompareParts(&none, two).outcome == Outcome::NoneHere);
}

void ResetForgetsEverything()
{
	CheckpointLog log;
	log.Saved(30, {1});
	log.Saved(60, {2});
	log.Confirm(30);
	log.Reset();
	log.Confirm(1000);
	CHECK(!log.Take());
	CHECK_EQ(log.Published(), 0u);
}

} // namespace

int main()
{
	KeepsEveryThirtiethFrame();
	PublishesOnlyConfirmedFrames();
	TheNewestSaveOfAFrameWins();
	PublishesInFrameOrder();
	ConfirmIsIdempotent();
	AFullOutboxDropsTheOldest();
	MorePendingThanTheWindowIsCounted();
	ResetForgetsEverything();
	PartSumsTravelWithTheirSave();
	ComparePartsNamesTheDifferingParts();
	std::printf("checkpoint log: passed\n");
	return 0;
}
