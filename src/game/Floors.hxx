#pragma once

// A stage's floors as a battle is launched on them, as the game's own Versus stage select offers them (S 0x9A8A70): all
// of them (no floor chosen, the select's default: the battle starts on floor 0 and moves to the next floor after each
// round won by KO that does not end the match, the "wall break"), or one fixed floor (the battle stays on it). Floors
// are counted from 0. The Setting's stage group carries it as the floor and the floor-change gate (VersusLaunch's
// StageGroup); whether a stage has the fixed floor asked for is the roster's (and, for a launch, CheckLaunch refuses a
// negative one). Includes: none.

namespace sfxt::game {

class Floors {
public:
	static constexpr Floors All() { return Floors(true, 0); }
	static constexpr Floors Fixed(int floor) { return Floors(false, floor); }

	constexpr bool AllFloors() const { return all_; }
	// The floor the battle starts on (0 for all floors), and whether it moves on after a KO round (the gate).
	constexpr int StartingFloor() const { return all_ ? 0 : fixed_; }
	constexpr bool Change() const { return all_; }
	constexpr bool operator==(const Floors&) const = default;

private:
	constexpr Floors(bool all, int fixed) : all_(all), fixed_(fixed) {}
	bool all_;
	int fixed_;
};

} // namespace sfxt::game
