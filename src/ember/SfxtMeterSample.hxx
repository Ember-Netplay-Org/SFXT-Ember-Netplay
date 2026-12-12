#pragma once

// What the library's frame meter is fed of SFxT's fighters (docs/design/EMBER_TRAINING.md, "The frame meter"), as SFV
// Ember's SfvMeterSample feeds it: each fighter's state as the library's status, and an attack's phase on each frame from
// its move's hitbox timeline (game::FighterReader's ActionFrame): before the script's first attack box startup, while
// one is out active, between two of them and after the last recovery, whether it touches anything or not. A script with
// no attack box of its own (a fireball's throw, a follow-up's landing) is its move's startup until the move has had an
// attack out, and its recovery after; a projectile coming out is such a move's one active frame, for the fighter who owns
// it alone (its own boxes are the projectile's, which travel). Pure.

#include "game/FighterReader.hxx"

#include "training/FrameMeter.hxx"

#include <array>
#include <cstdint>
#include <vector>

namespace sfxte {

using MeterPair = std::array<sf4e::training::FighterSample, 2>;

inline void ConfigureMeter(sf4e::training::FrameMeter& meter, const sf4e::training::MeterOptions& options) {
	meter.SetHistory(static_cast<std::size_t>(options.history));
	meter.SetContinuous(options.continuous);
	meter.SetProximityGuard(options.proximityGuard);
}

// An attack's phase at `frame` of a script whose attack boxes are `windows`: Out inside one, Before ahead of the first
// unless the move attacked already (Between), Between ahead of a later one, Done after the last; NoHit with none.
sf4e::bac::HitPhase WindowPhase(const std::vector<sfxt::game::ActionWindow>& windows, float frame, bool attackedBefore);

// The move a fighter's attack frames belong to: the number the meter tells moves apart by, the script that started it
// and whether it has had an attack out. Entering an attack state starts one; so does a script with attack boxes of its
// own following one that already attacked (a cancel into the next move). A script with none keeps the move (a landing).
struct MeterMove {
	std::uintptr_t serial = 0;
	int action = -1;
	bool attacked = false;
};

// Which side's projectile came out in an update.
using ProjectilesOut = std::array<bool, 2>;

class MeterFeed {
public:
	// One update's two fighters as the meter samples them, and whose projectile came out in it (one not seen before, or
	// one whose script started again): only its owner's move is active for it.
	MeterPair Feed(const sfxt::game::FighterFrames& fighters);
	const ProjectilesOut& ProjectilesCameOut() const { return projectilesOut_; }

private:
	sf4e::training::FighterSample Sample(const sfxt::game::FighterFrame& frame, MeterMove& move, bool projectileOut);

	std::array<MeterMove, 2> moves_{};
	std::uintptr_t serials_ = 0;
	std::vector<sfxt::game::ProjectileFrame> projectiles_; // as the update before left them
	ProjectilesOut projectilesOut_{};
};

// The library's sample of a fighter as the reader saw it, its attack phase not set.
sf4e::training::FighterSample MeterSample(const sfxt::game::FighterFrame& frame);

} // namespace sfxte
