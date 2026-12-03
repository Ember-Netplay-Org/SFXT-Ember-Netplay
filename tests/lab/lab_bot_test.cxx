// lab/LabBot (src/lab/LabBot.hxx): the same style and seed play the same pads frame for frame (the synctest's reference
// run depends on it), another seed or the other slot plays others, each style plays what it is for, and idle plays nothing.
// Also lab/LabOptions: the switches as documented, and every malformed one refused with its reason.

#include <array>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "lab/LabBot.hxx"
#include "lab/LabOptions.hxx"
#include "test_support.hxx"

using sfxt::lab::BotStyle;
using sfxt::lab::LabBot;
namespace pad = sfxt::lab::pad;

namespace {

constexpr int kFrames = 36000; // ten minutes of a battle

std::vector<std::array<std::uint16_t, 2>> Play(BotStyle style, std::uint32_t seed, int frames = kFrames) {
	LabBot bot(style, seed);
	std::vector<std::array<std::uint16_t, 2>> pads;
	pads.reserve(static_cast<std::size_t>(frames));
	for (int f = 0; f < frames; ++f) pads.push_back(bot.Next());
	return pads;
}

// Frames on which slot `slot` holds every bit of `bits`.
int Holding(const std::vector<std::array<std::uint16_t, 2>>& pads, int slot, std::uint16_t bits) {
	int n = 0;
	for (const auto& p : pads) n += (p[static_cast<std::size_t>(slot)] & bits) == bits ? 1 : 0;
	return n;
}

void TheSameSeedPlaysTheSameBattle() {
	for (const BotStyle style : {BotStyle::Mix, BotStyle::Fireballs, BotStyle::Supers, BotStyle::Pandora, BotStyle::Assault, BotStyle::Tags}) {
		CHECK(Play(style, 7) == Play(style, 7));
		CHECK(Play(style, 7) != Play(style, 8));
	}
}

void TheTwoSlotsPlayDifferently() {
	const auto pads = Play(BotStyle::Mix, 3);
	int same = 0;
	for (const auto& p : pads) same += p[0] == p[1] ? 1 : 0;
	CHECK(same < kFrames / 2);
}

void IdlePlaysNothing() {
	for (const auto& p : Play(BotStyle::Idle, 5)) CHECK(p[0] == 0 && p[1] == 0);
}

void EveryPadIsAButtonWord() {
	for (const BotStyle style : {BotStyle::Mix, BotStyle::Supers, BotStyle::Tags}) {
		for (const auto& p : Play(style, 11)) {
			for (const std::uint16_t word : p) CHECK((word & ~0x0FFFu) == 0);
		}
	}
}

void EachStylePlaysWhatItIsFor() {
	// Fireballs: the motion's last step (forward with a punch, after down-forward) far more often than in the mix.
	auto fireballSteps = [](const std::vector<std::array<std::uint16_t, 2>>& pads) {
		int n = 0;
		for (std::size_t f = 2; f < pads.size(); ++f) {
			const std::uint16_t before = pads[f - 2][0], now = pads[f][0];
			n += (before & pad::kDown) && (before & (pad::kLeft | pad::kRight)) && !(now & pad::kDown) &&
			             (now & (pad::kLP | pad::kMP | pad::kHP)) && (now & (pad::kLeft | pad::kRight))
			         ? 1 : 0;
		}
		return n;
	};
	CHECK(fireballSteps(Play(BotStyle::Fireballs, 2)) > 2 * fireballSteps(Play(BotStyle::Mix, 2)));
	// Supers: all three punches together.
	CHECK(Holding(Play(BotStyle::Supers, 2), 0, pad::kLP | pad::kMP | pad::kHP) > 2 * Holding(Play(BotStyle::Mix, 2), 0, pad::kLP | pad::kMP | pad::kHP));
	// Pandora and Cross Assault: MP+MK with down (Pandora) or back (Cross Assault), on their beat: about every 2 s.
	const auto pandora = Play(BotStyle::Pandora, 4);
	CHECK(Holding(pandora, 0, pad::kDown | pad::kTag) >= kFrames / 120);
	CHECK(Holding(pandora, 1, pad::kDown | pad::kTag) >= kFrames / 120);
	CHECK(Holding(Play(BotStyle::Assault, 4), 0, pad::kTag) >= kFrames / 120);
	// Tags: MP+MK about every second.
	CHECK(Holding(Play(BotStyle::Tags, 4), 0, pad::kTag) >= 2 * kFrames / 60);
}

void TheStylesAreNamed() {
	for (const BotStyle style : {BotStyle::Mix, BotStyle::Fireballs, BotStyle::Supers, BotStyle::Idle, BotStyle::Pandora, BotStyle::Assault, BotStyle::Tags})
		CHECK(sfxt::lab::ParseBotStyle(sfxt::lab::Name(style)) == style);
	CHECK(!sfxt::lab::ParseBotStyle("mash"));
}

// The switches.
sfxt::lab::Environment Env(std::map<std::string, std::string> values) {
	return [values = std::move(values)](const char* name) -> const char* {
		const auto at = values.find(name);
		return at == values.end() ? nullptr : at->second.c_str();
	};
}

void TheSwitchesReadAsDocumented() {
	CHECK(!sfxt::lab::SyncTestRequested(Env({})));
	std::string why;
	CHECK(!sfxt::lab::ReadLabOptions(Env({}), &why));
	const auto o = sfxt::lab::ReadLabOptions(Env({{"SFXT_SYNCTEST", "8,1234,mispredict"},
	                                              {"SFXT_LAB_BOT", "tags,9"},
	                                              {"SFXT_LAB_SEED", "0x12AB"},
	                                              {"SFXT_LAB_X1", "1"},
	                                              {"SFXT_LAB_DISCOVER", "600,60"},
	                                              {"SFXT_LAB_SHOTS", "100-102,200"},
	                                              {"SFXT_LAB_HITCH_MS", "20"},
	                                              {"SFXT_LAB_FRAMES", "2"},
	                                              {"SFXT_LAB_FRAME_DUMPS", "900-905,7"}}),
	                                         &why);
	CHECK(o.has_value());
	CHECK_EQ(o->distance, 8);
	CHECK_EQ(o->scheduleSeed, 1234u);
	CHECK(o->mispredict && o->x1 && !o->keepBytes && !o->soundLines);
	CHECK(o->bot == BotStyle::Tags && o->botSeed == 9u);
	CHECK_EQ(o->battleSeed, 0x12ABu);
	CHECK(o->discoverAt == std::vector<int>({60, 600}));
	CHECK(o->Shoots(100) && o->Shoots(102) && o->Shoots(200) && !o->Shoots(103) && !o->Shoots(99));
	CHECK_EQ(o->hitchMs, 20.0);
	CHECK_EQ(o->frameRecord, 2);
	CHECK(o->frameDumps == (std::vector<std::pair<int, int>>{{900, 905}, {7, 7}}));
	const auto reference = sfxt::lab::ReadLabOptions(Env({{"SFXT_SYNCTEST", "0"}}), &why);
	CHECK(reference && reference->distance == 0 && reference->battleSeed == 0x5EED0000u && reference->bot == BotStyle::Mix);
	CHECK(reference->frameRecord == 0 && reference->frameDumps.empty());
}

void BadSwitchesAreRefused() {
	for (const auto& [name, value] : std::vector<std::pair<std::string, std::string>>{
	         {"SFXT_SYNCTEST", "9"}, {"SFXT_SYNCTEST", "x"}, {"SFXT_SYNCTEST", "0,mispredict"}, {"SFXT_SYNCTEST", "2,seed"},
	         {"SFXT_LAB_BOT", "mash"}, {"SFXT_LAB_SEED", "zz"}, {"SFXT_LAB_DISCOVER", "-1"}, {"SFXT_LAB_SHOTS", "5-3"},
	         {"SFXT_LAB_HITCH_MS", "0"}, {"SFXT_LAB_FRAMES", "3"}, {"SFXT_LAB_FRAME_DUMPS", "10-20"}}) {
		std::map<std::string, std::string> values{{"SFXT_SYNCTEST", "1"}};
		values[name] = value;
		std::string why;
		CHECK(!sfxt::lab::ReadLabOptions(Env(values), &why));
		CHECK(why.find(name) != std::string::npos);
	}
}

} // namespace

int main() {
	TheSameSeedPlaysTheSameBattle();
	TheTwoSlotsPlayDifferently();
	IdlePlaysNothing();
	EveryPadIsAButtonWord();
	EachStylePlaysWhatItIsFor();
	TheStylesAreNamed();
	TheSwitchesReadAsDocumented();
	BadSwitchesAreRefused();
	return 0;
}
