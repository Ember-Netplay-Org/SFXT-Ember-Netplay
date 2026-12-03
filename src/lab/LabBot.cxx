#include "lab/LabBot.hxx"

#include <initializer_list>

namespace sfxt::lab {
namespace {

using namespace pad;

constexpr const char* kNames[] = {"mix", "fireballs", "supers", "idle", "pandora", "assault", "tags"};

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

} // namespace

const char* Name(BotStyle style) {
	return kNames[static_cast<std::size_t>(style)];
}

std::optional<BotStyle> ParseBotStyle(std::string_view name) {
	for (std::size_t i = 0; i < std::size(kNames); ++i) {
		if (name == kNames[i]) return static_cast<BotStyle>(i);
	}
	return std::nullopt;
}

LabBot::LabBot(BotStyle style, std::uint32_t seed) : style_(style) {
	for (std::size_t i = 0; i < slots_.size(); ++i) slots_[i].rng = Mixed(seed ^ static_cast<std::uint32_t>((i + 1) * 0x9E3779B9u));
}

std::array<std::uint16_t, LabBot::kSlots> LabBot::Next() {
	std::array<std::uint16_t, kSlots> pads{};
	for (std::size_t i = 0; i < slots_.size(); ++i) pads[i] = Step(slots_[i]);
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
	if (style_ == BotStyle::Idle) return 0;
	if (slot.size == 0) Plan(slot);
	const std::uint16_t pad = slot.queue[slot.head];
	slot.head = (slot.head + 1) % kQueue;
	--slot.size;
	return pad;
}

void LabBot::Push(Slot& slot, std::uint16_t pad, int frames) {
	for (int i = 0; i < frames && slot.size < kQueue; ++i) slot.queue[(slot.head + slot.size++) % kQueue] = pad;
}

bool LabBot::Scripted(Slot& slot) {
	const bool tags = style_ == BotStyle::Tags;
	if (!tags && style_ != BotStyle::Pandora && style_ != BotStyle::Assault) return false;
	if (frame_ < slot.lastScripted + (tags ? kTagBeat : kScriptBeat)) return false;
	slot.lastScripted = frame_;
	const std::uint16_t f = Draw(slot) % 2 ? kRight : kLeft, b = f ^ (kLeft | kRight);
	switch (style_) {
	case BotStyle::Pandora:
		for (const std::uint16_t step : {kDown, std::uint16_t{0}, kDown, static_cast<std::uint16_t>(kDown | kTag)}) Push(slot, step, 2);
		break;
	case BotStyle::Assault:
		for (const std::uint16_t step : {kDown, static_cast<std::uint16_t>(kDown | b), b, static_cast<std::uint16_t>(b | kTag)}) Push(slot, step, 2);
		break;
	default: // tags: a plain tag, or a tag cancel (a heavy button, then the tag while it hits)
		if (Draw(slot) % 2) Push(slot, Draw(slot) % 2 ? kHP : kHK, 4);
		Push(slot, kTag, 3);
		break;
	}
	Push(slot, 0, 6);
	return true;
}

// BotPads' macros, its odds and its timing: each step held two frames, then 0..5 frames of rest.
void LabBot::Plan(Slot& slot) {
	if (Scripted(slot)) return;
	const std::uint16_t f = Draw(slot) % 2 ? kRight : kLeft, b = f ^ (kLeft | kRight), d = kDown;
	const std::uint16_t p = std::array<std::uint16_t, 3>{kLP, kMP, kHP}[Draw(slot) % 3];
	const std::uint16_t k = std::array<std::uint16_t, 3>{kLK, kMK, kHK}[Draw(slot) % 3];
	int macro = static_cast<int>(Draw(slot) % 8);
	if (style_ == BotStyle::Fireballs && Draw(slot) % 4) macro = 0;
	if (style_ == BotStyle::Supers && Draw(slot) % 2) macro = Draw(slot) % 2 ? 3 : 8;
	auto steps = [&](std::initializer_list<int> list) {
		for (const int step : list) Push(slot, static_cast<std::uint16_t>(step), 2);
	};
	switch (macro) {
	case 0: steps({d, d | f, f | p}); break;                               // fireball
	case 1: steps({f, d, d | f | p}); break;                               // dragon punch
	case 2: steps({d, d | b, b | k}); break;                               // hurricane kick
	case 3: steps({d, d | f, f, d, d | f, f | kLP | kMP | kHP}); break;    // Super Art
	case 4: Push(slot, b, 50), Push(slot, static_cast<std::uint16_t>(f | p), 2); break;   // charge
	case 5: steps({kLP | kLK}); break;                                     // throw
	case 8: steps({d, d | f, f, d, d | f, f | kTag}); break;               // Cross Art
	default: {                                                             // mash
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
