// The I9 director override on a made-up Detail::Director: the pre-reset spectator clear, the post-reset masks and ready
// word, the mode-1 message rule, the switch, and the record kept across a battle's rounds.
#include "net/DirectorOverride.hxx"
#include "test_support.hxx"

#include <array>
#include <cstring>

using namespace sfxt::net;
namespace o = sfxt::net::override_offsets;

namespace {

struct Director {
	std::array<uint8_t, 0x200> bytes{};
	uint32_t Get(size_t offset) const {
		uint32_t v;
		std::memcpy(&v, bytes.data() + offset, 4);
		return v;
	}
	void Set(size_t offset, uint32_t v) { std::memcpy(bytes.data() + offset, &v, 4); }
	uint8_t* d() { return bytes.data(); }
};

static_assert(o::kExtent <= 0xB4, "the override stays out of the rings");

// What the original reset leaves: the masks rebuilt from the player types.
void OriginalReset(Director& dir, uint32_t key, uint32_t slots, uint32_t humans, uint32_t local, uint32_t remote) {
	dir.Set(o::kKey, key);
	dir.Set(o::kSlots, slots);
	dir.Set(o::kHumans, humans);
	dir.Set(o::kLocal, local);
	dir.Set(o::kRemote, remote);
	dir.Set(o::kMode, o::kModeLockstep);
}

void OneVersusOnePlayer() {
	// Slot 0 local human, slot 1 remote human.
	Director dir;
	dir.Set(o::kOnline, 1);
	OverrideRecord record;
	PreRoundReset(dir.d(), o::kInitKey, record);
	CHECK(!record.wasSpectator);
	OriginalReset(dir, o::kInitKey, 2, 0x3, 0x1, 0x2);
	PostRoundReset(dir.d(), o::kInitKey, record);
	CHECK_EQ(record.localHumans, 0x1u);
	CHECK_EQ(record.humans, 0x3u);
	CHECK_EQ(record.slots, 2u);
	CHECK_EQ(record.resets, 1);
	CHECK_EQ(dir.Get(o::kLocal), 0x3u);  // (1 << 2) - 1
	CHECK_EQ(dir.Get(o::kRemote), 0u);
	CHECK_EQ(dir.Get(o::kReady + 4 * 7), 0x3u);
	CHECK_EQ(dir.Get(o::kHumans), 0x3u); // left as it is
	CHECK_EQ(dir.Get(o::kSpectator), 0u);
}

void SpectatorIsClearedAndRemembered() {
	Director dir;
	dir.Set(o::kOnline, 1);
	dir.Set(o::kSpectator, 1);
	OverrideRecord record;
	PreRoundReset(dir.d(), o::kInitKey, record);
	CHECK(record.wasSpectator);
	CHECK_EQ(dir.Get(o::kSpectator), 0u);
	OriginalReset(dir, o::kInitKey, 2, 0x3, 0x0, 0x3);
	PostRoundReset(dir.d(), o::kInitKey, record);
	CHECK_EQ(record.localHumans, 0u); // a spectator owns no slot: bslots mask 0
	CHECK_EQ(dir.Get(o::kLocal), 0x3u);
	CHECK_EQ(dir.Get(o::kRemote), 0u);
	// Round 2: D+0x14 reads 0 now (the override cleared it), the role stays.
	PreRoundReset(dir.d(), 0, record);
	CHECK(record.wasSpectator);
	OriginalReset(dir, 0, 2, 0x3, 0x0, 0x3);
	PostRoundReset(dir.d(), 0, record);
	CHECK_EQ(dir.Get(o::kReady + 0), 0x3u);
	CHECK_EQ(record.resets, 2);
	CHECK_EQ(record.key, 0u);
}

void NewBattleStartsTheRecordOver() {
	Director dir;
	dir.Set(o::kSpectator, 1);
	OverrideRecord record;
	PreRoundReset(dir.d(), o::kInitKey, record);
	CHECK(record.wasSpectator);
	// The same director memory for the next battle, where this machine fights: Init sets D+0x14 = 0 and resets with key 7.
	dir.Set(o::kSpectator, 0);
	PreRoundReset(dir.d(), o::kInitKey, record);
	CHECK(!record.wasSpectator);
	CHECK_EQ(record.resets, 0);
	// Another director: a new record.
	Director other;
	PreRoundReset(other.d(), 1, record);
	CHECK(record.d == other.d());
}

void LocalPairAndCpu() {
	// 4 slots: a local pair (0, 1), a remote human (2), a computer (3, locally fed).
	Director dir;
	OverrideRecord record;
	PreRoundReset(dir.d(), 3, record);
	OriginalReset(dir, 3, 4, 0x7, 0xB, 0x4);
	PostRoundReset(dir.d(), 3, record);
	CHECK_EQ(record.localHumans, 0x3u);
	CHECK_EQ(dir.Get(o::kLocal), 0xFu);
	CHECK_EQ(dir.Get(o::kReady + 4 * 3), 0x7u);
}

void SlotCountsAndKeysAtTheEdges() {
	CHECK_EQ(AllSlotsOf(0), 0u);
	CHECK_EQ(AllSlotsOf(1), 0x1u);
	CHECK_EQ(AllSlotsOf(4), 0xFu);
	CHECK_EQ(AllSlotsOf(7), 0xFu);
	CHECK_EQ(AllSlotsOf(0xFFFFFFFF), 0xFu);
	// A key past the 8 ready words writes none (it would land in the rings).
	Director dir;
	dir.Set(0xB4, 0xDEADBEEF);
	OverrideRecord record;
	PreRoundReset(dir.d(), 8, record);
	OriginalReset(dir, 8, 2, 0x3, 0x1, 0x2);
	PostRoundReset(dir.d(), 8, record);
	CHECK(record.readyOutOfRange);
	CHECK_EQ(dir.Get(0xB4), 0xDEADBEEFu);
	CHECK_EQ(dir.Get(o::kLocal), 0x3u);
}

void ModeStaysLockstep() {
	Director dir;
	dir.Set(o::kMode, o::kModeRollback);
	CHECK(PostMessage(dir.d()));
	CHECK_EQ(dir.Get(o::kMode), o::kModeLockstep);
	CHECK(!PostMessage(dir.d()));
	dir.Set(o::kMode, 0);
	CHECK(!PostMessage(dir.d()));
	CHECK_EQ(dir.Get(o::kMode), 0u);
}

void TheSwitch() {
	CHECK(!OnlineRollbackEnabled(nullptr));
	CHECK(!OnlineRollbackEnabled(""));
	CHECK(!OnlineRollbackEnabled("0"));
	CHECK(!OnlineRollbackEnabled("no"));
	CHECK(OnlineRollbackEnabled("1"));
	CHECK(OnlineRollbackEnabled("2"));
	CHECK(OverrideActive(true, 1, true));
	CHECK(!OverrideActive(false, 1, true));
	CHECK(!OverrideActive(true, 0, true));  // an offline director
	CHECK(!OverrideActive(true, 1, false)); // the game folder's xlive.dll
}

} // namespace

int main() {
	OneVersusOnePlayer();
	SpectatorIsClearedAndRemembered();
	NewBattleStartsTheRecordOver();
	LocalPairAndCpu();
	SlotCountsAndKeysAtTheEdges();
	ModeStaysLockstep();
	TheSwitch();
	std::puts("SfxtDirectorOverride: ok");
	return 0;
}
