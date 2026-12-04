#pragma once

// The cockpit's life bars across a rollback (docs/design/EMBER_ROLLBACK_CORE.md sections 3.4 R51-R53, 4.8 and 5.2).
//
// The cockpit swaps a team's life bars when the simulation tags a fighter in, but only while its cached point index still
// names the fighter tagging out, and that cache is in no memento: a tag a rollback took back left the bars on the wrong
// fighter for the rest of the battle. So the cache (4 words: current and previous point index of side 0, then side 1)
// goes into each save slot and comes back with it. A tag in a replayed frame updates the cache only, and after the outer
// frame the bars are swapped to match the cache wherever a rollback made the two differ. The game's own tags keep the
// bars and the cache together, so a battle without a rollback never reaches the engine from here.
//
// The cockpit is followed only inside a netplay battle (BeginBattle to EndBattle) and is the first one that swaps in it;
// another cockpit, and every swap outside a netplay battle, is the game's alone, so a cockpit that outlived its battle is
// never read (SFXT-15). Inside one, the cockpit's own rewinding of its newest n events is turned off (n = 0): rollback
// restores the bars itself, and the rewinding undid each swap a frame later (R52). Everything runs on the game thread.
// Includes: BattleAddresses and HookSet (Windows and Detours), nothing of the library or netplay.

#include <array>
#include <cstdint>
#include <optional>

#include "game/BattleAddresses.hxx"
#include "game/HookSet.hxx"
#include "game/battle/RollbackWindow.hxx"

namespace sfxt::game {

// What a resync asks of the game, apart from the hooks.
class HudEngine {
public:
	virtual ~HudEngine() = default;
	// Swaps `side`'s life bars of `cockpit` from point index `from` to `to`, as the game does on a tag.
	virtual void Show(std::uint8_t* cockpit, int side, std::uint32_t from, std::uint32_t to) = 0;
};

enum class HudChange {
	RunGame, // the game's swap runs now
	Absorb   // a replayed frame's swap: only the cache changed
};

class HudResync {
public:
	static constexpr int kSlots = static_cast<int>(kRollbackWindowFrames); // the save slots (the core uses 10)

	HudResync(); // over the game's own cockpit
	explicit HudResync(HudEngine& engine);
	HudResync(const HudResync&) = delete;
	HudResync& operator=(const HudResync&) = delete;
	~HudResync();

	// The change hook and the two cancel hooks, for the exe image at `image`. One owner per process: the hooks reach it
	// through a static set here.
	void InstallInto(HookSet& hooks, const BattleAddresses& addresses, const void* image = MainImage());

	void BeginBattle(); // a netplay battle starts: no cockpit followed, every slot empty
	void EndBattle();   // the cockpit is dropped

	void Save(int slot);    // the cache into the slot (nothing is followed yet: the slot stays empty)
	void Restore(int slot); // the slot's cache back (an empty slot: the cache before the first tag); the bars lag until AfterFrame
	void AfterFrame();      // after each outer frame: the bars follow the cache
	// The frame being simulated replays (SimFrame sets it around every frame): its swaps update the cache only.
	void SetReplaying(bool replaying) { replaying_ = replaying; }

	// The change hook's decision for a swap of `side` to point index `index` on `cockpit`.
	HudChange OnChange(std::uint8_t* cockpit, int side, std::uint32_t index);
	bool Active() const { return active_; }

	// Each side's point index as the cockpit's cache holds it (battle state: saved and restored with the frames), and as it
	// was before the battle's first tag; nullopt until a tag made the cockpit known. For the lab's coverage line.
	struct Points {
		std::array<std::uint32_t, 2> start{}, now{};
	};
	std::optional<Points> PointIndices() const {
		if (!cockpit_) return std::nullopt;
		return Points{{base_[0], base_[2]}, {CacheWords()[0], CacheWords()[2]}};
	}

private:
	using Cache = std::array<std::uint32_t, 4>;
	struct Slot {
		Cache words{};
		bool saved = false;
	};

	std::uint32_t* CacheWords() const { return reinterpret_cast<std::uint32_t*>(cockpit_ + 8); }

	bool replaying_ = false;
	HudEngine* engine_;
	bool active_ = false;
	std::uint8_t* cockpit_ = nullptr; // cockpit data +0x44, adopted at the battle's first tag
	Cache base_{};                    // the cache before that tag
	std::array<std::uint32_t, 2> shown_{}; // the point index the bars show, per side
	bool dirty_ = false;              // a rollback touched the cache since the last AfterFrame
	std::array<Slot, kSlots> slots_;
};

} // namespace sfxt::game
