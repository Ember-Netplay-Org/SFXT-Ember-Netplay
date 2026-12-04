#pragma once

// What the library's frame meter is fed of SFxT's fighters (docs/design/EMBER_TRAINING.md, "The frame meter"), as SFV
// Ember's SfvMeterSample feeds it: each fighter's state as the library's status (MeterSample), and the phases of an
// attack (MeterFeed). SFxT gives no frame on which an attack's boxes come out (FighterReader.hxx), so an attack's phases
// are told by its contact: the frames before the first hit or block are its startup, the frame it connects on is
// active, the frames after it its recovery (between two hits of one move: recovery too, as the library draws a gap).
// That is known only once the move connects or ends, so the feed holds the frames of a move still undecided and hands
// them on, both fighters' together and in order, as soon as it is decided: the meter runs a move's length behind at
// most (kMostHeld frames). A move that ends without contact is drawn as an attack, its phases unknown. Pure.

#include "game/FighterReader.hxx"

#include "training/FrameMeter.hxx"

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <vector>

namespace sfxte {

using MeterPair = std::array<sf4e::training::FighterSample, 2>;

// The library's sample of a fighter as the reader saw it, its attack phase not set.
sf4e::training::FighterSample MeterSample(const sfxt::game::FighterFrame& frame);

class MeterFeed {
public:
	static constexpr std::size_t kMostHeld = 180;
	// One update's two fighters: the samples the meter observes now, oldest first (none while a move is undecided).
	std::vector<MeterPair> Feed(const std::array<sfxt::game::FighterFrame, 2>& fighters);
	std::size_t Held() const { return held_.size(); }

private:
	// A side's move: which (a serial, 0 for none), whether it has connected, and what the side was last frame.
	struct Move {
		std::uintptr_t serial = 0;
		bool contacted = false;
		bool reacting = false; // in hitstun, blockstun or held, last frame
		bool frozen = false;
	};
	struct HeldFrame {
		MeterPair samples;
		std::array<bool, 2> undecided{};
	};
	void Decide(int side, sf4e::bac::HitPhase phase);
	// The held frames up to the first undecided one.
	std::vector<MeterPair> Release();

	std::array<Move, 2> moves_{};
	std::uintptr_t serials_ = 0;
	std::deque<HeldFrame> held_;
};

} // namespace sfxte
