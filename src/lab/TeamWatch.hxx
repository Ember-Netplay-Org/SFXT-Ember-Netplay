#pragma once

// lab/TeamWatch: what the teams do that the Match director does not tally (EMBER_ROLLBACK_INGAME.md "Coverage"), read
// from the fighters and the teams themselves, and the lab's gauge setting.
//
// Read (corpus, Steam addresses; checked against the coverage lines of a tags run, see the doc):
//   - the HUD cockpit's point index per side (objects.hudCockpit: +0x54 its data, the cache at +0x44 + 8, current and
//     previous of side 0, then side 1; the fighter's own index, 0/1 on side 0 and 2/3 on side 1). The game moves it on a
//     tag, a Cross Assault's start and a Pandora, and its HUD undo takes it back with a rollback (HudUndo.hxx). A change
//     on a live frame of the Fight scene is counted as "tag side N". It agrees with the fighters' tag-out flag +0x1ACC
//     going 0 to 1 (f1-uwz-n1-tags, 12-04: 23 and 23); the HUD's index also names the point fighter (SlotForwards).
//   - each fighter (Chara::Detail::Actor) +0x1C30 its index (vf15),
//     +0x1AD0 its Cross Assault role (2 the one who started it, 1 the partner; S 0x8DEBB0), +0x94 the flags of the move
//     it performs (SkillState::vf15 S 0x8A9EA0 writes the move record's +0x12, or 0x1000, and ORs 0x200 in a Cross
//     Assault, 0x2000 with a command gem; the Match director tallies hits by the same bits: 0x2, 0x20, 0x40, 0x80,
//     0x100), counted per bit as it comes on ("move 0x40"): every move performed, hit or not;
//   - each team's Team::Detail::StatusComponent +0x30 the Cross Gauge, +0x34 its cap, 16.16 fixed point, 400.0 a bar
//     (vf20 S 0x860610 adds and clamps, vf21 S 0x8603E0 spends).
// A Cross Assault entry is a role going from 0 to 1 or 2.
//
// The gauge setting (SFXT_LAB_GAUGE=full) puts each team's gauge at three bars (or its cap, if lower) before every
// update, the first play's and the replay's alike: a function of the state, so a replay repeats it. It lets the bot's
// Super Arts, Cross Arts and Cross Assaults happen (the Match director's "AssaultStart" stayed 0 without it). Lab only.
//
// Game thread only. Includes: the battle objects.

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>

#include "game/battle/BattleObjects.hxx"
#include "lab/LabBot.hxx"

namespace sfxt::lab {

class TeamWatch {
public:
	static constexpr int kFighters = 4, kTeams = 2;
	static constexpr std::int32_t kBar = 400 << 16, kFullGauge = 3 * kBar;

	// A battle starts: nothing seen yet.
	void Begin();
	// After a live frame: tags and Cross Assault entries since the last call (counted only when `fight`), and the highest
	// gauge so far.
	void Live(const game::BattleSystem& s, bool fight);
	// The battle's counts as coverage keys ("tag side 0" 12, "assault entry" 2, "gauge bars max team 0" 3).
	std::map<std::string, int> Counts() const;

	// Each input slot's forward, for a battle of `sides`' slots (game::SlotsOf): a fighter's facing (+0x1A90, set by
	// S 0x8D54A0: 1 turns the model round, facing left; 0 facing right). With one human a side (2 slots) slot s is side s,
	// whose point fighter is index 2 * s + the cockpit's point index of the side (fighters 0 and 1 are side 0's: the two
	// Cross Assault starters at round start are 0 and 2), or the side's first before any tag. With two a side (4 slots)
	// slot k plays fighter k (docs/design/EMBER_2V2.md). The slots past the battle's read Unknown.
	static std::array<Forward, LabBot::kMaxSlots> SlotForwards(const game::BattleSystem& s, game::SidePlayers sides);

	// SFXT_LAB_GAUGE=full: every team's gauge to three bars, or its cap when that is lower.
	static void FillGauges(const game::BattleSystem& s);

private:
	struct Fighter {
		bool seen = false;
		std::uint32_t assault = 0, moveFlags = 0;
	};
	std::array<Fighter, kFighters> fighters_{};
	std::optional<std::array<std::uint32_t, 2>> points_; // each side's point index at the last live frame
	std::map<std::string, int> counts_;
	std::array<std::int32_t, kTeams> gaugeMax_{};
};

} // namespace sfxt::lab
