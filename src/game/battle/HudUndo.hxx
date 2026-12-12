#pragma once

// The cockpit's life bars across a rollback (docs/design/EMBER_ROLLBACK_CORE.md sections 3.4 R51-R53 and 4.8).
//
// The game's HUD rolls back by itself (Steam S 0x84C360, 0x849D30, 0x84C710, 0xBB88F0, 0xBB9940). Every event that
// moves the bars is queued for the frame: Change (a tag), PandoraStart and PandoraEnd, CombinationStart and
// CombinationEnd (Cross Assault), the gauge and gem events; Change, PandoraStart and CombinationStart also move the
// side's point index. Each memento record (the cockpit's slot 6) commits the frame's events as one entry of a 30-deep
// history, one for the cockpit and one for the bars, and the cockpit's restore (slot 7) undoes the newest n entries of
// both: the point index goes back and the bars play each event's undo. The engine takes n from its input clock, which
// stands still on a frame the pause bits freeze while Ember records every GGPO frame, so its n is not the number of
// records made since the restored one. Inside a netplay battle the two undo hooks therefore take Ember's count: the
// entries recorded after the restored state's save along the current timeline for the length of a load's restore
// (Rewind), and 0 at any other time (R52). The count follows frames, not slots: a load may take the state from a slot
// saved on a timeline an earlier load dropped (the sync test does), whose state is the same as the current timeline's
// save of that frame but whose entries are not.
// Outside a netplay battle the engine's own n passes. Game thread only. Includes: BattleAddresses and HookSet (Windows
// and Detours), nothing of the library or netplay.

#include <array>
#include <optional>

#include "game/BattleAddresses.hxx"
#include "game/HookSet.hxx"

namespace sfxt::game {

class BattleSystem;
class HudUndo {
public:
	HudUndo() = default;
	HudUndo(const HudUndo&) = delete;
	HudUndo& operator=(const HudUndo&) = delete;
	~HudUndo();

	// The two undo hooks, for the exe image at `image`. One owner per process: the hooks reach it through a static here.
	void InstallInto(HookSet& hooks, const BattleAddresses& addresses, const void* image = MainImage());

	void BeginBattle(); // a netplay battle starts: no save yet
	void EndBattle();

	// A memento record of the state at GGPO frame `frame`: the HUD committed one history entry (the cockpit's and the
	// bars'). Inside a netplay battle only.
	void Saved(int frame);
	// Sparse replay saves can leave the last tag or bar change in the cockpit's pending queue.
	void CommitPending(const BattleSystem& system, int frame);
	bool CanRewind(int frame, int current) const;

	// One load's restore of the state saved at `frame`: the entries recorded after the newest save of that frame are
	// undone, and those saves leave the timeline. A frame the timeline does not hold undoes none (asserted).
	class Rewind {
	public:
		Rewind(HudUndo& hud, int frame);
		~Rewind();
		Rewind(const Rewind&) = delete;
		Rewind& operator=(const Rewind&) = delete;

	private:
		HudUndo& hud_;
	};

	// How many of the newest history entries an undo removes, where the engine asked for `engineCount`.
	int UndoCount(int engineCount) const;

private:
	bool HasPending(int frame) const;
	int LastSave(int frame) const;

	static constexpr int kKept = 64;

	std::size_t Index(int at) const { return static_cast<std::size_t>((oldest_ + at) % kKept); } // the timeline's `at`th save

	std::optional<int> count_; // none outside a netplay battle (the engine counts); inside one a Rewind's entries, else 0
	std::array<int, kKept> frames_{}; // the saves' frames along the current timeline, a ring from oldest_, kept_ of them
	int oldest_ = 0;
	int kept_ = 0;
};

} // namespace sfxt::game
