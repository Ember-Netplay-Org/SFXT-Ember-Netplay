#pragma once

// The Training battle's pads for Ember's lab (docs/design/EMBER_TRAINING.md, "The lab"), at the game's own input layer:
// the input director's four pad words (+0x2C, one per player record, absolute directions: LP 0x10, MP 0x20, HP 0x200, LK
// 0x40, MK 0x80, HK 0x800, up 1, down 2, left 4, right 8, Start 0x4000, Select 0x8000; the tag is MP + MK), each frame
// after the game's last writer of them (BattleAddresses training.padsPlayback: a lock keeps Start alone, the game's own
// recorder plays its slot) and before they are queued for the frame the battle acts on (the director's own one-frame
// lag). The owner reads and rewrites them there: the frame is the battle's, so a recording plays frame-exact.
//
// Which words are whose, and the dummy's control, are in the battle's live Setting (System +0x0C: the copy S 0x818110
// makes of the Request's at the battle's start, which every reader re-reads each frame; the Request's own is never read
// again): each chara record's player record is its pad slot, and a player record's kind and device say how it plays.
// Game thread. Includes: the C++ library alone.

#include "BattleAddresses.hxx"
#include "HookSet.hxx"

#include <array>
#include <cstdint>
#include <optional>

namespace sfxt::game {

constexpr int kPadSlots = 4;
using PadWords = std::array<std::uint32_t, kPadSlots>;

// Only inside the System update that owns a native Watch. The game calls the
// decoder between these two callbacks, before putting the words on its queue.
class ReplayFeed {
public:
	virtual ~ReplayFeed() = default;
	virtual void BeforeRead(unsigned cursor) = 0;
	virtual void AfterRead(std::uint32_t* words) = 0;
	class Scope {
	public:
		explicit Scope(ReplayFeed& feed);
		~Scope();
		Scope(const Scope&) = delete;
		Scope& operator=(const Scope&) = delete;
	};
};

// The owner: called each time an offline battle's director has its pad words for a frame, with them to read and write.
using PadsOwner = void (*)(PadWords& words);
void SetPadsOwner(PadsOwner owner);

// The hook into `hooks` for the exe at `image` (before the hooks are committed). Once per process.
void InstallTrainingPads(HookSet& hooks, const BattleAddresses& addresses, const void* image = MainImage());

// The battle System's live Setting (System +0x0C), null when it has none.
std::uint8_t* LiveSetting(void* system);

// The pad slots a Training battle's sides play from: the player's point (chara 0) and the dummy's two charas (2, 3).
struct TrainingSlots {
	int player = -1;
	std::array<int, 2> dummy{-1, -1};
	friend bool operator==(const TrainingSlots&, const TrainingSlots&) = default;
};
// None when a chara record's player record is not a pad slot.
std::optional<TrainingSlots> ReadTrainingSlots(const std::uint8_t* live);

// A player record's control.
struct PlayerControl {
	int kind = -1, device = -1;
	friend bool operator==(const PlayerControl&, const PlayerControl&) = default;
};
// What the lab gives the dummy while it plays it: its pad word, no device (readPads leaves the word 0 for the lab's).
constexpr PlayerControl kLabControl{0, -1};
std::optional<PlayerControl> ReadControl(const std::uint8_t* live, int player);
bool WriteControl(std::uint8_t* live, int player, const PlayerControl& control);
// Training's own dummy action, the first Training option (setting::kDummyAction), as the battle has it.
int ReadDummyAction(const std::uint8_t* live);

} // namespace sfxt::game
