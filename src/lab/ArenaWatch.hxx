#pragma once

// lab/ArenaWatch (with SFXT_LAB_TRACE): in the updates of the traced battle frames (first play and replay) and their restores, every
// word of a Vfx container's arena (the bytes its memento copies) the update changed, by container and slot, with the
// slot's object as the container holds it: listed, pending or neither, its spawn id and alive words, and where the
// object's own pointers to them sit in the slot. Lines `watch: <frame> <play|replay|restore> #<container> slot <s> obj <addr>
// <listed|free> spawn <id> alive <a>: +<off> <old>-><new> ...`. The hunt for the depth-2 stop (EMBER_ROLLBACK_INGAME.md:
// a container's slot word one tick behind after a replay of two updates). After a restore of a traced frame, the Eva pools
// against the state the first play's update of that frame started from (`watch: F restore pool P ...`: entries whose
// bytes or free/live state differ). Reads the game, writes nothing. Lab only;
// game thread; Windows x86.

#include <array>
#include <cstdint>
#include <utility>
#include <vector>

#include "game/battle/BattleObjects.hxx"
#include "game/battle/EffectState.hxx"
#include "netplay/NetplayLog.hxx"

namespace sfxt::lab {

class ArenaWatch {
public:
	ArenaWatch(netplay::LogSink log, std::vector<std::pair<int, int>> ranges) : log_(std::move(log)), ranges_(std::move(ranges)) {}

	// Before the update that starts from the state saved for `frame` (`what`: play or replay), or before a restore of it.
	void Before(const game::BattleSystem& s, int frame, const char* what);
	// After it: the changed words.
	void After(const game::BattleSystem& s);

private:
	struct Arena {
		std::uintptr_t container = 0;
		std::vector<std::uint8_t> bytes;
	};
	struct Pools {
		int frame = -1;
		std::array<std::vector<std::uint8_t>, game::eva::kPoolCount> bytes, free;
	};
	bool Watching(int frame) const;
	void LogSlot(const game::BattleSystem& s, std::size_t index, std::uintptr_t container, std::size_t slot, std::size_t sliceSize,
	             const std::uint8_t* before, const std::uint8_t* after) const;
	void SnapshotPools(const game::BattleSystem& s, int frame);
	void ComparePools(const game::BattleSystem& s) const;
	std::array<Pools, 4> poolSnapshots_;

	netplay::LogSink log_;
	std::vector<std::pair<int, int>> ranges_;
	std::vector<Arena> arenas_;
	int frame_ = -1;
	const char* what_ = "";
	bool armed_ = false;
};

} // namespace sfxt::lab
