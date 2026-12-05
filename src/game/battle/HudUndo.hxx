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
// records made since the restored one for the length of a load's restore (Rewind), and 0 at any other time (R52).
// Outside a netplay battle the engine's own n passes. Game thread only. Includes: BattleAddresses and HookSet (Windows
// and Detours), nothing of the library or netplay.

#include <optional>

#include "game/BattleAddresses.hxx"
#include "game/HookSet.hxx"

namespace sfxt::game {

class HudUndo {
public:
	HudUndo() = default;
	HudUndo(const HudUndo&) = delete;
	HudUndo& operator=(const HudUndo&) = delete;
	~HudUndo();

	// The two undo hooks, for the exe image at `image`. One owner per process: the hooks reach it through a static here.
	void InstallInto(HookSet& hooks, const BattleAddresses& addresses, const void* image = MainImage());

	void BeginBattle(); // a netplay battle starts
	void EndBattle();

	// One load's restore: the history entries recorded after the restored record are `records`.
	class Rewind {
	public:
		Rewind(HudUndo& hud, int records);
		~Rewind();
		Rewind(const Rewind&) = delete;
		Rewind& operator=(const Rewind&) = delete;

	private:
		HudUndo& hud_;
	};

	// How many of the newest history entries an undo removes, where the engine asked for `engineCount`.
	int UndoCount(int engineCount) const;

private:
	std::optional<int> count_; // none outside a netplay battle (the engine counts); inside one a Rewind's records, else 0
};

} // namespace sfxt::game
