// VfxReclaim (src/game/VfxReclaim): a dead Vfx object is held until its death leaves the effect ring, in death order,
// and a restore forgets the deaths it undoes.
#include <doctest/doctest.h>

#include "game/battle/VfxReclaim.hxx"

#include <vector>

using namespace sfxt::game;

namespace {
constexpr VfxObject kSpark = 0x2000, kTrail = 0x3000;
constexpr VfxContainer kContainer = 0x9000, kOtherContainer = 0xA000;

// One reclaim's question in the update of `frame`.
bool Keep(VfxReclaim& reclaim, VfxObject object, bool alive, std::uint32_t frame) {
	reclaim.BeginUpdate(frame);
	return reclaim.KeepAlive(kContainer, object, alive);
}
} // namespace

TEST_CASE("a dead object is kept until its death leaves the ring, then reclaimed once") {
	VfxReclaim reclaim;
	CHECK(Keep(reclaim, kSpark, true, 99));
	CHECK(reclaim.Held() == 0);
	CHECK(Keep(reclaim, kSpark, false, 100)); // dies in the update after frame 100's save
	for (std::uint32_t frame = 101; frame < 100 + VfxReclaim::kHoldFrames; ++frame) CHECK(Keep(reclaim, kSpark, false, frame));
	CHECK(reclaim.Held() == 1);
	CHECK_FALSE(Keep(reclaim, kSpark, false, 100 + VfxReclaim::kHoldFrames)); // frame 100 left the ring
	CHECK(reclaim.Held() == 0);
}

TEST_CASE("asked twice in one reclaim (list and group), a death is noted once") {
	VfxReclaim reclaim;
	CHECK(Keep(reclaim, kSpark, false, 5));
	CHECK(Keep(reclaim, kSpark, false, 5));
	CHECK(reclaim.Held() == 1);
	CHECK_FALSE(Keep(reclaim, kSpark, false, 5 + VfxReclaim::kHoldFrames));
}

TEST_CASE("deaths are reclaimed in the order they happened") {
	VfxReclaim reclaim;
	Keep(reclaim, kTrail, false, 10);
	Keep(reclaim, kSpark, false, 12);
	const std::uint32_t first = 10 + VfxReclaim::kHoldFrames;
	CHECK_FALSE(Keep(reclaim, kTrail, false, first));
	CHECK(Keep(reclaim, kSpark, false, first));
	CHECK(Keep(reclaim, kSpark, false, first + 1));
	CHECK_FALSE(Keep(reclaim, kSpark, false, first + 2));
}

TEST_CASE("a restore to the death's frame or before undoes it; the corrected timeline's death counts afresh") {
	VfxReclaim reclaim;
	Keep(reclaim, kTrail, false, 20); // the mispredicted hit killed the fireball's trail
	reclaim.Restored(20); // back to the state saved before that update: the trail was alive
	CHECK(reclaim.Held() == 0);
	CHECK(Keep(reclaim, kTrail, true, 20)); // the arena copy made it alive again
	CHECK(Keep(reclaim, kTrail, false, 30)); // it dies later on the corrected timeline
	CHECK(Keep(reclaim, kTrail, false, 29 + VfxReclaim::kHoldFrames));
	CHECK_FALSE(Keep(reclaim, kTrail, false, 30 + VfxReclaim::kHoldFrames));
}

TEST_CASE("a restore after the death keeps holding it") {
	VfxReclaim reclaim;
	Keep(reclaim, kSpark, false, 20);
	reclaim.Restored(21);
	CHECK(reclaim.Held() == 1);
	CHECK_FALSE(Keep(reclaim, kSpark, false, 20 + VfxReclaim::kHoldFrames));
}

TEST_CASE("an object reported alive again is no longer held") {
	VfxReclaim reclaim;
	Keep(reclaim, kSpark, false, 3);
	CHECK(Keep(reclaim, kSpark, true, 4));
	CHECK(reclaim.Held() == 0);
}

TEST_CASE("past kMaxHeld a death is reclaimed at once and counted") {
	VfxReclaim reclaim;
	for (VfxObject i = 0; i < VfxReclaim::kMaxHeld; ++i) CHECK(Keep(reclaim, 0x10000 + i * 0x100, false, 1));
	CHECK_FALSE(Keep(reclaim, kSpark, false, 1));
	CHECK(reclaim.Overflows() == 1);
	CHECK(reclaim.Held() == VfxReclaim::kMaxHeld);
	reclaim.Clear();
	CHECK(reclaim.Held() == 0);
	CHECK(Keep(reclaim, kSpark, false, 2));
}

TEST_CASE("a restore to the reclaim's update or before makes the replay of that update kill the object again, once") {
	VfxReclaim reclaim;
	CHECK(Keep(reclaim, kSpark, false, 100));
	const std::uint32_t reclaimed = 100 + VfxReclaim::kHoldFrames;
	CHECK_FALSE(Keep(reclaim, kSpark, false, reclaimed)); // killed and unlinked in this update
	std::vector<VfxObject> killed;
	const auto kill = [&](VfxObject o) { killed.push_back(o); };
	reclaim.BeginUpdate(reclaimed);
	reclaim.TakeOwedKills(kContainer, kill);
	CHECK(killed.empty()); // the first play's own reclaim: nothing owed
	reclaim.Restored(reclaimed - 2); // back before it: the object's slice is dead again, and off the list
	for (std::uint32_t frame = reclaimed - 2; frame < reclaimed; ++frame) {
		reclaim.BeginUpdate(frame);
		reclaim.TakeOwedKills(kContainer, kill);
	}
	CHECK(killed.empty());
	reclaim.BeginUpdate(reclaimed);
	reclaim.TakeOwedKills(kOtherContainer, kill); // another container's reclaim: not its object
	CHECK(killed.empty());
	reclaim.TakeOwedKills(kContainer, kill);
	reclaim.TakeOwedKills(kContainer, kill); // once only
	CHECK(killed == std::vector<VfxObject>{kSpark});
	CHECK(reclaim.KillsRepeated() == 1);
	reclaim.Restored(reclaimed + 1); // a restore after the reclaim owes nothing
	reclaim.BeginUpdate(reclaimed);
	reclaim.TakeOwedKills(kContainer, kill);
	CHECK(killed.size() == 1);
	reclaim.Clear();
	reclaim.Restored(0);
	reclaim.BeginUpdate(reclaimed);
	reclaim.TakeOwedKills(kContainer, kill);
	CHECK(killed.size() == 1); // a cleared battle owes nothing
}
