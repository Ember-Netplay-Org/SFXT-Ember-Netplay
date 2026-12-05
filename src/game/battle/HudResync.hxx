#pragma once

// The cockpit's life bars across a rollback (docs/design/EMBER_ROLLBACK_CORE.md sections 3.4 R51-R53, 4.8 and 5.2).
//
// The game's HUD rolls back by itself (Steam S 0x84C360, 0x849D30, 0x84C710, 0xBB88F0, 0xBB9940). Every event that
// moves the bars is queued for the frame: Change (a tag), PandoraStart and PandoraEnd, CombinationStart and
// CombinationEnd (Cross Assault), the gauge and gem events. Change, PandoraStart and CombinationStart also move the
// side's point index in the cockpit's cache. Each memento record (the cockpit's slot 6) commits the frame's events as one
// entry of a 30-deep history, one for the cockpit and one for the bars, and the cockpit's restore (slot 7) undoes the
// newest n entries of both: the point index goes back and the bars play each event's undo. The engine takes n from its
// input clock, which stands still on a frame the pause bits freeze while Ember still records every GGPO frame, so its n
// falls short across a freeze. FRaccie's first key {frame, 0} made it the whole history at every restore, and every
// swap came undone a frame later (R52). Inside a netplay battle Ember gives both undos its own count instead: the records
// made since the restored one, for the length of the load's restore (Rewind), and 0 at any other time.
//
// So the bars follow every event the history holds, a Cross Assault and a Pandora as a tag. Before this the undo was
// held at 0 and only Change was followed: a Cross Assault replayed by a rollback put the partner's bar in front of the
// other fighter's damage (Discord 12-05).
//
// The cockpit is the one the battle's first rewind undoes, followed only inside a netplay battle (BeginBattle to
// EndBattle), so a cockpit that outlived its battle is never read (SFXT-15). Game thread only. Includes: BattleAddresses
// and HookSet (Windows and Detours), nothing of the library or netplay.

#include <array>
#include <cstdint>
#include <optional>

#include "game/BattleAddresses.hxx"
#include "game/HookSet.hxx"

namespace sfxt::game {

class HudResync {
public:
	HudResync() = default;
	HudResync(const HudResync&) = delete;
	HudResync& operator=(const HudResync&) = delete;
	~HudResync();

	// The two undo hooks, for the exe image at `image`. One owner per process: the hooks reach it through a static here.
	void InstallInto(HookSet& hooks, const BattleAddresses& addresses, const void* image = MainImage());

	void BeginBattle(); // a netplay battle starts: no cockpit followed yet
	void EndBattle();   // the cockpit is dropped

	// One load's restore: the history entries recorded after the restored record are `records`.
	class Rewind {
	public:
		Rewind(HudResync& hud, int records);
		~Rewind();
		Rewind(const Rewind&) = delete;
		Rewind& operator=(const Rewind&) = delete;

	private:
		HudResync& hud_;
	};

	// How many of the newest history entries an undo of `cockpit` removes, where the engine asked for `engineCount`.
	// `cockpit` is the cockpit data (its critical section is 0x44 before it); the bars' undo passes null.
	int UndoCount(std::uint8_t* cockpit, int engineCount);

	// Each side's point index in the cockpit's cache (battle state: the history's undo keeps it); nullopt until the
	// battle's first rewind met the cockpit. For the lab's coverage line.
	std::optional<std::array<std::uint32_t, 2>> PointIndices() const;

private:
	bool active_ = false;
	std::optional<int> rewind_;       // inside a Rewind: the records to undo
	std::uint8_t* cockpit_ = nullptr; // cockpit data +0x44, met in the battle's first rewind
};

} // namespace sfxt::game
