#pragma once

// lab/LabBot (docs/design/EMBER_ROLLBACK_CORE.md sections 5.4 and 7, rung R2): the pads of every input slot of a lab Versus
// battle, from a profile and a seed: two slots, one a side, in a 1v1; four with two humans a side (docs/design/EMBER_2V2.md:
// side 0's point, its partner, side 1's point, its partner), each slot a bot of its own on its side. FRaccie's BotPads (MIT, see LICENSE) is the model: motion macros between bursts of
// mashing, each step held for two frames, with a short rest after each macro. It is a pure function of (profile, seed,
// frame): no process id, no clock, no global, so the same seed plays the same battle twice.
//
// A profile is one typed choice of what the battle should exercise. `standard` is the default: a broad mix that never
// asks for Pandora (Pandora ends the round when its timer runs out, so a bot that falls into it plays short rounds and
// reaches little else: Kate, 12-04). Each other profile drives one thing:
//   standard   fireballs, dragon punches, hurricane kicks, Super Arts, charge moves, throws, mashing, and a raw tag every
//              few seconds; no Cross Art, no Pandora, no Cross Assault
//   fireballs  three macros in four are fireballs (projectile trails, hit sparks, projectile clashes)
//   supers     half the macros are Super Arts (qcf qcf + three punches): the blackout and its camera
//   crossarts  half the macros are Cross Arts (qcf qcf + MP+MK): both partners in one cinematic
//   pandora    standard, and every two seconds Pandora (down, down + MP+MK; it takes only below a quarter of the life bar)
//   assault    standard, and every two seconds Cross Assault (qcb + MP+MK, with three bars): both partners on screen
//   tags       standard, and every second a tag: raw, a tag cancel after a heavy button, or a Cross Rush (LP MP HP HP)
//   throws     half the macros are throws, and the other side techs a throw now and then (both sides throw)
//   corner     side 0's slots walk forward and attack, side 1's hold back and block: the KOs land in a corner, where a
//              multi-floor stage changes floor (the "wall break")
//   idle       no input at all: the rounds end by time-out
//   taunt      standard, and a taunt (HP+HK) every second: the gems whose condition a taunt feeds (Psychoblue's
//              Defense-set repro), with the fight's hits around it
//   mirror     standard on side 0; each slot of side 1 plays its side 0 counterpart's pad with left and right swapped, so a mirror match (the same
//              team on both sides) stays symmetric: trades, double KOs and drawn time-outs
//   motion     only five grounded motions in a fixed cycle every 180 frames: QCF+MP, DP+MP, QCB+MK, QCF+MK, QCB+MP;
//              each direction and the final button held two frames, otherwise neutral; forward follows the native slot
//              side (side 0 starts on the left, forward right; side 1 the opposite), no draw and no other action
// Every profile but `pandora` and `crossarts` presses MP+MK (the tag button pair, Pandora's buttons) only when the
// last kNeutralBeforePair frames hold at most one press of down (neutral frames are queued first when needed), so the
// game's command reader never sees down, down + MP+MK; Cross Assault's quarter circle back is one press of down.
// The pad bits are the battle's (as BotPads): 1 up, 2 down, 4 and 8 the two horizontals (which one is forward depends on
// the side: side 0 starts on the left; a caller that reads the game passes each side's forward to Next, and the meter
// moves (Super Art, Cross Art, Cross Assault) then use it: a Cross Art input backwards is qcb qcb + MP+MK, a Cross
// Assault; without it they take a random direction, as every other macro does). Unlike the training editor, this bot
// feeds the native pads directly, so the six attacks use the battle's bit assignments.

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

#include "game/SidePlayers.hxx"
#include "netplay/PadButtons.hxx"

namespace sfxt::lab {

enum class BotProfile : std::uint8_t { Standard, Fireballs, Supers, CrossArts, Pandora, Assault, Tags, Throws, Corner, Idle, Taunt, Mirror, Motion };
// A bot as a switch names it: its profile and seed (SFXT_NETPLAY_BOT, lab/LabOptions).
struct BotChoice {
	BotProfile profile = BotProfile::Standard;
	std::uint32_t seed = 1;
};
const char* Name(BotProfile profile);
std::optional<BotProfile> ParseBotProfile(std::string_view name);

// Which horizontal is forward for a side's point fighter, when the caller knows.
enum class Forward : std::uint8_t { Unknown, Right, Left };

namespace pad {
constexpr std::uint16_t kUp = 0x1, kDown = 0x2, kLeft = 0x4, kRight = 0x8;
constexpr auto kLP = netplay::kLp, kMP = netplay::kMp, kHP = netplay::kHp;
constexpr auto kLK = netplay::kLk, kMK = netplay::kMk, kHK = netplay::kHk;
constexpr std::uint16_t kTag = kMP | kMK;
} // namespace pad

class LabBot {
public:
	static constexpr int kMaxSlots = 4;
	static constexpr std::uint32_t kBattleSeedStep = 0x9E3779B9u; // battle n of a run: the seeds moved on by n - 1 steps
	static constexpr int kNeutralBeforePair = 14; // the window that may hold one press of down before MP+MK

	// A bot for every input slot of a battle of `sides` (game::SlotsOf); `played`: the slots whose pads it gives, as a mask
	// (bit k slot k; the others read 0, though every slot's stream runs as if it played, so a slot plays alike with any mask).
	LabBot(BotProfile profile, std::uint32_t seed, game::SidePlayers sides = game::SidePlayers::One, std::uint8_t played = 0x0F);

	// Every slot's pads for the next frame (the slots past Slots() read 0): one call per battle frame, whether or not the
	// battle reads them. `forward`: each slot's fighter's forward now, for the moves planned in this call.
	std::array<std::uint16_t, kMaxSlots> Next(std::array<Forward, kMaxSlots> forward = {});
	int Slots() const { return game::SlotsOf(sides_); }

	BotProfile Profile() const { return profile_; }
	std::uint64_t Frame() const { return frame_; }

private:
	static constexpr std::size_t kQueue = 128; // the longest macro (a charge, 52 frames), a neutral lead-in and a rest
	struct Slot {
		std::size_t index = 0;
		int side = 0;
		std::uint32_t rng = 1;
		std::array<std::uint16_t, kQueue> queue{};
		std::size_t head = 0, size = 0;
		std::uint64_t lastScripted = 0; // the frame the last scripted move was planned
		int sincePress = 1 << 20, sincePressBefore = 1 << 20; // frames queued since the last two presses of down
		bool holdingDown = false;
		Forward forward = Forward::Unknown;
	};

	static std::uint32_t Draw(Slot& slot); // xorshift32
	std::uint16_t Step(Slot& slot);
	void Plan(Slot& slot);
	void PlanMotion(Slot& slot);
	void Macro(Slot& slot, int macro);
	// A random horizontal, or for a meter move the side's forward when known (the draw is made either way, so the
	// stream of choices does not depend on what the caller knows).
	std::uint16_t Horizontal(Slot& slot, bool meterMove);
	void Push(Slot& slot, std::uint16_t pad, int frames);
	// A scripted move the profile plays on its own beat (Pandora, Cross Assault, a tag), or false.
	bool Scripted(Slot& slot);
	bool KeepsPairAwayFromDown() const { return profile_ != BotProfile::Pandora && profile_ != BotProfile::CrossArts; }

	BotProfile profile_;
	std::uint64_t frame_ = 0;
	game::SidePlayers sides_;
	std::uint8_t played_;
	std::array<Slot, kMaxSlots> bots_{};
};

} // namespace sfxt::lab
