#pragma once

// lab/TeamWatch: what the teams do that the Match director does not tally (EMBER_ROLLBACK_INGAME.md "Coverage"), read
// from the fighters and the teams themselves, and the lab's gauge setting.
//
// Read (corpus, Steam addresses; checked against the coverage lines of a tags run, see the doc):
//   - each fighter (Chara::Detail::Actor) +0x1C30 its index (vf15), +0x1ACC 1 while it is off point (tagged out, or
//     waiting to come in: set by the ring-out state S 0x8AAE00 and by the tag S 0x8DC260 on the fighter going out,
//     cleared on tag-in S 0x8ECEE0), +0x1AB8 the kind of its last tag-in (written on the fighter coming in by S 0x8DC260),
//     +0x1AD0 its Cross Assault role (2 the one who started it, 1 the partner; S 0x8DEBB0), +0x94 the flags of the move
//     it performs (SkillState::vf15 S 0x8A9EA0 writes the move record's +0x12, or 0x1000, and ORs 0x200 in a Cross
//     Assault, 0x2000 with a command gem; the Match director tallies hits by the same bits: 0x2, 0x20, 0x40, 0x80,
//     0x100), counted per bit as it comes on ("move 0x40"): every move performed, hit or not;
//   - each team's Team::Detail::StatusComponent +0x30 the Cross Gauge, +0x34 its cap, 16.16 fixed point, 400.0 a bar
//     (vf20 S 0x860610 adds and clamps, vf21 S 0x8603E0 spends).
// A tag-in is a fighter's off-point word going from 1 to 0 on a live frame of the Fight scene (a round's reset is not
// one), counted by the kind the game wrote; a Cross Assault entry is a role going from 0 to 1 or 2.
//
// The gauge setting (SFXT_LAB_GAUGE=full) puts each team's gauge at three bars (or its cap, if lower) before every
// update, the first play's and the replay's alike: a function of the state, so a replay repeats it. It lets the bot's
// Super Arts, Cross Arts and Cross Assaults happen (the Match director's "AssaultStart" stayed 0 without it). Lab only.
//
// Game thread only. Includes: the battle objects.

#include <array>
#include <cstdint>
#include <map>
#include <string>

#include "game/battle/BattleObjects.hxx"

namespace sfxt::lab {

class TeamWatch {
public:
	static constexpr int kFighters = 4, kTeams = 2;
	static constexpr std::int32_t kBar = 400 << 16, kFullGauge = 3 * kBar;

	// A battle starts: nothing seen yet.
	void Begin();
	// After a live frame: tag-ins and Cross Assault entries since the last call (counted only when `fight`), and the
	// highest gauge so far.
	void Live(const game::BattleSystem& s, bool fight);
	// The battle's counts as coverage keys ("tag-in kind 0" 12, "assault entry" 2, "gauge bars max team 0" 3).
	std::map<std::string, int> Counts() const;

	// SFXT_LAB_GAUGE=full: every team's gauge to three bars, or its cap when that is lower.
	static void FillGauges(const game::BattleSystem& s);

private:
	struct Fighter {
		bool seen = false;
		std::uint32_t offPoint = 0, assault = 0, moveFlags = 0;
	};
	std::array<Fighter, kFighters> fighters_{};
	std::map<std::string, int> counts_;
	std::array<std::int32_t, kTeams> gaugeMax_{};
};

} // namespace sfxt::lab
