#include "lab/LabBot.hxx"

#include <initializer_list>

namespace sfxt::lab {
namespace {

using namespace pad;

constexpr const char* kNames[] = {"standard", "fireballs", "supers", "crossarts", "pandora", "assault",
                                  "tags",     "throws",    "corner", "idle",      "taunt",   "mirror", "motion"};
static_assert(std::size(kNames) == static_cast<std::size_t>(BotProfile::Motion) + 1);

// splitmix32-style finaliser: one seed gives each slot an unrelated, non-zero xorshift state.
std::uint32_t Mixed(std::uint32_t x) {
	x ^= x >> 16;
	x *= 0x7FEB352Du;
	x ^= x >> 15;
	x *= 0x846CA68Bu;
	x ^= x >> 16;
	return x ? x : 0x9E3779B9u;
}

constexpr std::uint64_t kScriptBeat = 120; // Pandora and Cross Assault: every two seconds
constexpr std::uint64_t kTagBeat = 60;     // tags: every second
constexpr std::uint64_t kRawTagBeat = 300; // standard: a raw tag every five seconds
constexpr std::uint64_t kTauntBeat = 60;   // taunt: every second
constexpr std::uint64_t kMotionBeat = 180; // motion: one grounded special input every three seconds

// The macros (Plan draws one of eight; the profiles bias the draw).
enum Macro : int { kFireball, kDragonPunch, kHurricane, kSuperArt, kCharge, kThrow, kMash, kMash2, kCrossArt };

} // namespace

const char* Name(BotProfile profile) {
	return kNames[static_cast<std::size_t>(profile)];
}

std::optional<BotProfile> ParseBotProfile(std::string_view name) {
	for (std::size_t i = 0; i < std::size(kNames); ++i) {
		if (name == kNames[i]) return static_cast<BotProfile>(i);
	}
	return std::nullopt;
}

LabBot::LabBot(BotProfile profile, std::uint32_t seed, game::SidePlayers sides, std::uint8_t played)
	: profile_(profile), sides_(sides), played_(played) {
	for (std::size_t i = 0; i < bots_.size(); ++i) {
		bots_[i].index = i;
		bots_[i].side = game::SideOfSlot(sides_, static_cast<int>(i));
		bots_[i].rng = Mixed(seed ^ static_cast<std::uint32_t>((i + 1) * 0x9E3779B9u));
	}
}

std::array<std::uint16_t, LabBot::kMaxSlots> LabBot::Next(std::array<Forward, kMaxSlots> forward) {
	std::array<std::uint16_t, kMaxSlots> pads{};
	for (int i = 0; i < Slots(); ++i) {
		bots_[static_cast<std::size_t>(i)].forward = forward[static_cast<std::size_t>(i)];
		pads[static_cast<std::size_t>(i)] = Step(bots_[static_cast<std::size_t>(i)]);
	}
	if (profile_ == BotProfile::Mirror) { // each slot of side 1 plays the pad of the slot across, left and right swapped
		for (int i = 0; i < Slots(); ++i) {
			if (game::SideOfSlot(sides_, i) != 1) continue;
			const std::uint16_t from = pads[static_cast<std::size_t>(game::AcrossSlot(sides_, i))], sides = kLeft | kRight, turned = from & sides;
			pads[static_cast<std::size_t>(i)] =
				static_cast<std::uint16_t>((from & ~sides) | (turned == kLeft ? kRight : turned == kRight ? kLeft : turned));
		}
	}
	for (std::size_t i = 0; i < pads.size(); ++i)
		if (!(played_ & (1u << i))) pads[i] = 0;
	++frame_;
	return pads;
}
std::uint32_t LabBot::Draw(Slot& slot) {
	slot.rng ^= slot.rng << 13;
	slot.rng ^= slot.rng >> 17;
	slot.rng ^= slot.rng << 5;
	return slot.rng;
}

std::uint16_t LabBot::Step(Slot& slot) {
	if (profile_ == BotProfile::Idle) return 0;
	if (slot.size == 0) Plan(slot);
	const std::uint16_t pad = slot.queue[slot.head];
	slot.head = (slot.head + 1) % kQueue;
	--slot.size;
	return pad;
}

// Queues `pad` for `frames` frames. An MP+MK press comes only when the window before it holds at most one press of down
// (neutral frames are queued first when needed), except in the profiles that ask for down, down + MP+MK on purpose.
void LabBot::Push(Slot& slot, std::uint16_t pad, int frames) {
	const auto queue = [&](std::uint16_t word) {
		if (slot.size == kQueue) return;
		slot.queue[(slot.head + slot.size++) % kQueue] = word;
		const bool down = (word & kDown) != 0;
		++slot.sincePress, ++slot.sincePressBefore;
		if (down && !slot.holdingDown) slot.sincePressBefore = slot.sincePress, slot.sincePress = 0;
		slot.holdingDown = down;
	};
	if ((pad & kTag) == kTag && KeepsPairAwayFromDown() && slot.sincePressBefore < kNeutralBeforePair) {
		const int lead = kNeutralBeforePair - slot.sincePressBefore;
		for (int i = 0; i < lead; ++i) queue(static_cast<std::uint16_t>(pad & kDown)); // a down held on is no new press
	}
	for (int i = 0; i < frames; ++i) queue(pad);
}

bool LabBot::Scripted(Slot& slot) {
	std::uint64_t beat = 0;
	switch (profile_) {
	case BotProfile::Pandora:
	case BotProfile::Assault: beat = kScriptBeat; break;
	case BotProfile::Tags: beat = kTagBeat; break;
	case BotProfile::Taunt: beat = kTauntBeat; break;
	case BotProfile::Standard:
	case BotProfile::Mirror: beat = kRawTagBeat; break;
	default: return false;
	}
	if (frame_ < slot.lastScripted + beat) return false;
	slot.lastScripted = frame_;
	const std::uint16_t f = Horizontal(slot, profile_ == BotProfile::Assault), b = f ^ (kLeft | kRight);
	switch (profile_) {
	case BotProfile::Pandora:
		for (const std::uint16_t step : {kDown, std::uint16_t{0}, kDown, static_cast<std::uint16_t>(kDown | kTag)}) Push(slot, step, 2);
		break;
	case BotProfile::Assault:
		for (const std::uint16_t step : {kDown, static_cast<std::uint16_t>(kDown | b), b, static_cast<std::uint16_t>(b | kTag)}) Push(slot, step, 2);
		break;
	case BotProfile::Tags:
		switch (Draw(slot) % 3) {
		case 0: Push(slot, Draw(slot) % 2 ? kHP : kHK, 4); break;               // a tag cancel: the tag while the button hits
		case 1:
			for (const std::uint16_t button : {kLP, kMP, kHP, kHP}) Push(slot, button, 3), Push(slot, 0, 3); // Cross Rush
			break;
		default: break; // a raw tag
		}
		Push(slot, kTag, 3);
		break;
	case BotProfile::Taunt: Push(slot, static_cast<std::uint16_t>(kHP | kHK), 4); break;
	default: Push(slot, kTag, 3); break; // standard: a raw tag
	}
	Push(slot, 0, 6);
	return true;
}

// BotPads' macros, its odds and its timing: each step held two frames, then 0..5 frames of rest.
void LabBot::Plan(Slot& slot) {
	if (profile_ == BotProfile::Motion) {
		PlanMotion(slot);
		return;
	}
	if (Scripted(slot)) return;
	int macro = static_cast<int>(Draw(slot) % 8);
	switch (profile_) {
	case BotProfile::Fireballs: macro = Draw(slot) % 4 ? kFireball : macro; break;
	case BotProfile::Supers: macro = Draw(slot) % 2 ? kSuperArt : macro; break;
	case BotProfile::CrossArts: macro = Draw(slot) % 2 ? kCrossArt : macro; break;
	case BotProfile::Throws: macro = Draw(slot) % 2 ? kThrow : macro; break;
	default: break;
	}
	if (profile_ == BotProfile::Corner) {
		// Side 0 presses forward (right, from the left) and attacks; side 1 holds back (right too) and blocks.
		if (slot.side == 1) return Push(slot, static_cast<std::uint16_t>(kRight | (Draw(slot) % 3 ? 0 : kDown)), 8);
		Push(slot, kRight, 6 + static_cast<int>(Draw(slot) % 10));
		return Macro(slot, macro);
	}
	Macro(slot, macro);
}

// The motion profile: a fixed five-move cycle derived from frame_ alone (beat 0 at frame 0), no draw and no other
// action. Each direction and the final button are held two frames; everything between the six-frame motion and the
// next 180-frame beat is neutral. The forward direction follows the slot's native side (side 0 starts on the left,
// forward right; side 1 the opposite).
void LabBot::PlanMotion(Slot& slot) {
	const std::uint64_t beat = frame_ / kMotionBeat;
	const int offset = static_cast<int>(frame_ % kMotionBeat);
	if (offset >= 6) {
		const int remaining = static_cast<int>(kMotionBeat) - offset;
		Push(slot, 0, remaining < static_cast<int>(kQueue) ? remaining : static_cast<int>(kQueue));
		return;
	}
	const std::uint16_t f = slot.side == 0 ? kRight : kLeft;
	const std::uint16_t b = static_cast<std::uint16_t>(f ^ (kLeft | kRight));
	const std::uint16_t d = kDown;
	auto steps = [&](std::initializer_list<int> list) {
		for (const int step : list) Push(slot, static_cast<std::uint16_t>(step), 2);
	};
	switch (beat % 5) {
	case 0: steps({d, d | f, f | kMP}); break; // QCF+MP
	case 1: steps({f, d, d | f | kMP}); break; // DP+MP
	case 2: steps({d, d | b, b | kMK}); break; // QCB+MK
	case 3: steps({d, d | f, f | kMK}); break; // QCF+MK
	default: steps({d, d | b, b | kMP}); break; // QCB+MP
	}
}

std::uint16_t LabBot::Horizontal(Slot& slot, bool meterMove) {
	const std::uint16_t drawn = Draw(slot) % 2 ? kRight : kLeft;
	if (!meterMove || slot.forward == Forward::Unknown) return drawn;
	return slot.forward == Forward::Right ? kRight : kLeft;
}

void LabBot::Macro(Slot& slot, int macro) {
	const std::uint16_t f = profile_ == BotProfile::Corner ? kRight : Horizontal(slot, macro == kSuperArt || macro == kCrossArt);
	const std::uint16_t b = f ^ (kLeft | kRight), d = kDown;
	const std::uint16_t p = std::array<std::uint16_t, 3>{kLP, kMP, kHP}[Draw(slot) % 3];
	const std::uint16_t k = std::array<std::uint16_t, 3>{kLK, kMK, kHK}[Draw(slot) % 3];
	auto steps = [&](std::initializer_list<int> list) {
		for (const int step : list) Push(slot, static_cast<std::uint16_t>(step), 2);
	};
	switch (macro) {
	case kFireball: steps({d, d | f, f | p}); break;
	case kDragonPunch: steps({f, d, d | f | p}); break;
	case kHurricane: steps({d, d | b, b | k}); break;
	case kSuperArt: steps({d, d | f, f, d, d | f, f | kLP | kMP | kHP}); break;
	case kCharge: Push(slot, b, 50), Push(slot, static_cast<std::uint16_t>(f | p), 2); break;
	case kThrow: steps({f | kLP | kLK}); break;
	case kCrossArt: steps({d, d | f, f, d, d | f, f | kTag}); break;
	default: { // mash: single buttons only, so never MP+MK
		const int presses = 1 + static_cast<int>(Draw(slot) % 8);
		const std::uint16_t direction = Draw(slot) % 9 ? std::array<std::uint16_t, 4>{0, d, f, b}[Draw(slot) % 4] : kUp;
		const std::uint16_t button = static_cast<std::uint16_t>(0x10u << (Draw(slot) % 8));
		Push(slot, static_cast<std::uint16_t>(direction | button), 2 * presses);
		break;
	}
	}
	Push(slot, 0, static_cast<int>(Draw(slot) % 6));
}

} // namespace sfxt::lab
