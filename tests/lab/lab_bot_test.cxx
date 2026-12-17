// lab/LabBot (src/lab/LabBot.hxx): the same profile and seed play the same pads frame for frame (the synctest's reference
// run depends on it), another seed or the other slot plays others, each profile plays what it is for, only pandora and
// crossarts ever press MP+MK soon after a down, and idle plays nothing.
// Also lab/LabOptions: the switches as documented, and every malformed one refused with its reason.

#include <array>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "battle/NetplayBattle.hxx"
#include "lab/LabBot.hxx"
#include "lab/LabOptions.hxx"
#include "lab/NetplayBot.hxx"
#include "test_support.hxx"

using sfxt::lab::BotProfile;
using sfxt::lab::LabBot;
namespace pad = sfxt::lab::pad;

namespace {

constexpr int kFrames = 36000; // ten minutes of a battle

std::vector<std::array<std::uint16_t, LabBot::kMaxSlots>> Play(BotProfile profile, std::uint32_t seed, int frames = kFrames,
	sfxt::game::SidePlayers sides = sfxt::game::SidePlayers::One) {
	LabBot bot(profile, seed, sides);
	std::vector<std::array<std::uint16_t, LabBot::kMaxSlots>> pads;
	pads.reserve(static_cast<std::size_t>(frames));
	for (int f = 0; f < frames; ++f) pads.push_back(bot.Next());
	return pads;
}

// Frames on which slot `slot` holds every bit of `bits`.
int Holding(const std::vector<std::array<std::uint16_t, LabBot::kMaxSlots>>& pads, int slot, std::uint16_t bits) {
	int n = 0;
	for (const auto& p : pads) n += (p[static_cast<std::size_t>(slot)] & bits) == bits ? 1 : 0;
	return n;
}

constexpr BotProfile kAll[] = {BotProfile::Standard, BotProfile::Fireballs, BotProfile::Supers, BotProfile::CrossArts,
                               BotProfile::Pandora,  BotProfile::Assault,   BotProfile::Tags,   BotProfile::Throws,
                               BotProfile::Corner,   BotProfile::Idle,      BotProfile::Taunt,  BotProfile::Mirror,
                               BotProfile::Motion};

void TheSameSeedPlaysTheSameBattle() {
	for (const BotProfile profile : kAll) {
		if (profile == BotProfile::Idle) continue;
		CHECK(Play(profile, 7) == Play(profile, 7));
		if (profile != BotProfile::Motion) CHECK(Play(profile, 7) != Play(profile, 8));
	}
}

// Frames on which a slot presses MP+MK with two presses of down in the `window` frames before (Pandora's command: down,
// down + MP+MK).
int PairSoonAfterDown(const std::vector<std::array<std::uint16_t, LabBot::kMaxSlots>>& pads, int slot, int window) {
	int n = 0, sincePress = 1 << 20, sincePressBefore = 1 << 20;
	bool holding = false;
	for (const auto& p : pads) {
		const std::uint16_t word = p[static_cast<std::size_t>(slot)];
		const bool down = (word & pad::kDown) != 0;
		++sincePress, ++sincePressBefore;
		if (down && !holding) sincePressBefore = sincePress, sincePress = 0;
		holding = down;
		if ((word & pad::kTag) == pad::kTag && sincePressBefore <= window) ++n;
	}
	return n;
}

void OnlyPandoraAndCrossArtsPressThePairAfterADown() {
	for (const BotProfile profile : kAll) {
		const auto pads = Play(profile, 21);
		const bool asks = profile == BotProfile::Pandora || profile == BotProfile::CrossArts;
		for (int slot = 0; slot < 2; ++slot) {
			if (asks) CHECK(PairSoonAfterDown(pads, slot, LabBot::kNeutralBeforePair) > 0);
			else CHECK_EQ(PairSoonAfterDown(pads, slot, LabBot::kNeutralBeforePair), 0);
		}
	}
}

void TheTwoSlotsPlayDifferently() {
	const auto pads = Play(BotProfile::Standard, 3);
	int same = 0;
	for (const auto& p : pads) same += p[0] == p[1] ? 1 : 0;
	CHECK(same < kFrames / 2);
}

// Mirror: side 1's pad is side 0's with left and right swapped, every frame.
void MirrorPlaysTheTurnedPad() {
	for (const auto& p : Play(BotProfile::Mirror, 5)) {
		const std::uint16_t a = p[0], b = p[1];
		CHECK((a & ~(pad::kLeft | pad::kRight)) == (b & ~(pad::kLeft | pad::kRight)));
		CHECK(((a & pad::kLeft) != 0) == ((b & pad::kRight) != 0));
		CHECK(((a & pad::kRight) != 0) == ((b & pad::kLeft) != 0));
	}
	CHECK(sfxt::lab::ParseBotProfile("mirror") == BotProfile::Mirror);
}

// Two humans a side (EMBER_2V2.md): four slots, side 0's point and partner, then side 1's. A 1v1 bot's two slots play
// what they always did (the four-slot bot's first two slots are those same streams), and leaves slots 2 and 3 at 0.
constexpr sfxt::game::SidePlayers kPairs = sfxt::game::SidePlayers::Two;

void FourSlotsPlayTwoASide() {
	const auto two = Play(BotProfile::Standard, 9, 6000);
	const auto four = Play(BotProfile::Standard, 9, 6000, kPairs);
	for (const auto& p : two) CHECK(p[2] == 0 && p[3] == 0);
	int busy[LabBot::kMaxSlots] = {};
	for (std::size_t f = 0; f < four.size(); ++f) {
		CHECK(four[f][0] == two[f][0] && four[f][1] == two[f][1]);
		for (std::size_t s = 0; s < four[f].size(); ++s) busy[s] += four[f][s] ? 1 : 0;
	}
	for (const int frames : busy) CHECK(frames > 1000);
	const LabBot pairs(BotProfile::Standard, 1, kPairs), singles(BotProfile::Standard, 1);
	CHECK(pairs.Slots() == 4 && singles.Slots() == 2);
	// The played mask: the other slots read 0, and a played slot's stream is the same as with every slot played.
	LabBot only(BotProfile::Standard, 9, kPairs, 0x2);
	for (int f = 0; f < 6000; ++f) {
		const auto p = only.Next();
		CHECK(p[0] == 0 && p[2] == 0 && p[3] == 0 && p[1] == four[static_cast<std::size_t>(f)][1]);
	}
	// Mirror: side 1's point mirrors side 0's point, its partner side 0's partner. Corner: both of side 1 hold back.
	for (const auto& p : Play(BotProfile::Mirror, 5, 6000, kPairs)) {
		for (std::size_t s = 0; s < 2; ++s) {
			const std::uint16_t a = p[s], b = p[s + 2];
			CHECK((a & ~(pad::kLeft | pad::kRight)) == (b & ~(pad::kLeft | pad::kRight)));
			CHECK(((a & pad::kLeft) != 0) == ((b & pad::kRight) != 0));
		}
	}
	const auto corner = Play(BotProfile::Corner, 4, 6000, kPairs);
	CHECK(Holding(corner, 2, pad::kRight) == 6000 && Holding(corner, 3, pad::kRight) == 6000);
}

std::uint16_t Turned(std::uint16_t word) {
	const std::uint16_t sides = pad::kLeft | pad::kRight;
	const std::uint16_t turned = word & sides;
	return static_cast<std::uint16_t>((word & ~sides) |
		(turned == pad::kLeft ? pad::kRight : turned == pad::kRight ? pad::kLeft : turned));
}

// The motion profile: a fixed five-move grounded cycle on a 180-frame beat, only the motion's directions and final
// button held two frames each, otherwise neutral. Slot 0 faces right (side 0), slot 1 left (side 1); four-slot bots
// have slots 0/1 identical and 2/3 the horizontal mirror. No draw, so the seed does not change it.
void MotionPlaysTheGroundedMovesInCycle() {
	constexpr int kBeat = 180;
	const std::array<std::array<std::uint16_t, 3>, 5> moves{{
		{pad::kDown, static_cast<std::uint16_t>(pad::kDown | pad::kRight), static_cast<std::uint16_t>(pad::kRight | pad::kMP)},
		{pad::kRight, pad::kDown, static_cast<std::uint16_t>(pad::kDown | pad::kRight | pad::kMP)},
		{pad::kDown, static_cast<std::uint16_t>(pad::kDown | pad::kLeft), static_cast<std::uint16_t>(pad::kLeft | pad::kMK)},
		{pad::kDown, static_cast<std::uint16_t>(pad::kDown | pad::kRight), static_cast<std::uint16_t>(pad::kRight | pad::kMK)},
		{pad::kDown, static_cast<std::uint16_t>(pad::kDown | pad::kLeft), static_cast<std::uint16_t>(pad::kLeft | pad::kMP)},
	}};
	auto expected = [&](int frame) -> std::uint16_t {
		const int beat = frame % kBeat;
		if (beat >= 6) return 0;
		return moves[static_cast<std::size_t>((frame / kBeat) % 5)][static_cast<std::size_t>(beat / 2)];
	};
	constexpr int kFrames = 2 * 5 * kBeat; // two full cycles
	const auto two = Play(BotProfile::Motion, 901, kFrames);
	for (int f = 0; f < kFrames; ++f) {
		const auto& p = two[static_cast<std::size_t>(f)];
		CHECK_EQ(p[0], expected(f));
		CHECK_EQ(p[1], Turned(expected(f)));
		CHECK_EQ(p[2], std::uint16_t{0});
		CHECK_EQ(p[3], std::uint16_t{0});
	}
	CHECK(Play(BotProfile::Motion, 901, kFrames) == Play(BotProfile::Motion, 902, kFrames));
	const auto four = Play(BotProfile::Motion, 901, 5 * kBeat, kPairs);
	for (const auto& p : four) {
		CHECK_EQ(p[1], p[0]);
		CHECK_EQ(p[3], p[2]);
		CHECK_EQ(p[2], Turned(p[0]));
		for (const std::uint16_t word : p)
			CHECK((word & ~(pad::kDown | pad::kLeft | pad::kRight | pad::kMP | pad::kMK)) == 0);
	}
}

void IdlePlaysNothing() {
	for (const auto& p : Play(BotProfile::Idle, 5)) CHECK(p[0] == 0 && p[1] == 0);
}

void EveryPadIsAButtonWord() {
	for (const BotProfile profile : kAll) {
		for (const auto& p : Play(profile, 11)) {
			for (const std::uint16_t word : p) CHECK((word & ~0x0FFFu) == 0);
		}
	}
}

void EachProfilePlaysWhatItIsFor() {
	// Fireballs: the motion's last step (forward with a punch, after down-forward) far more often than in the mix.
	auto fireballSteps = [](const std::vector<std::array<std::uint16_t, LabBot::kMaxSlots>>& pads) {
		int n = 0;
		for (std::size_t f = 2; f < pads.size(); ++f) {
			const std::uint16_t before = pads[f - 2][0], now = pads[f][0];
			n += (before & pad::kDown) && (before & (pad::kLeft | pad::kRight)) && !(now & pad::kDown) &&
			             (now & (pad::kLP | pad::kMP | pad::kHP)) && (now & (pad::kLeft | pad::kRight))
			         ? 1 : 0;
		}
		return n;
	};
	CHECK(fireballSteps(Play(BotProfile::Fireballs, 2)) > 2 * fireballSteps(Play(BotProfile::Standard, 2)));
	// Supers: all three punches together.
	CHECK(Holding(Play(BotProfile::Supers, 2), 0, pad::kLP | pad::kMP | pad::kHP) > 2 * Holding(Play(BotProfile::Standard, 2), 0, pad::kLP | pad::kMP | pad::kHP));
	// Pandora and Cross Assault: MP+MK with down (Pandora) or back (Cross Assault), on their beat: about every 2 s.
	const auto pandora = Play(BotProfile::Pandora, 4);
	CHECK(Holding(pandora, 0, pad::kDown | pad::kTag) >= kFrames / 120);
	CHECK(Holding(pandora, 1, pad::kDown | pad::kTag) >= kFrames / 120);
	CHECK(Holding(Play(BotProfile::Assault, 4), 0, pad::kTag) >= kFrames / 120);
	// Tags: MP+MK about every second.
	CHECK(Holding(Play(BotProfile::Tags, 4), 0, pad::kTag) >= 2 * kFrames / 60);
	// Throws: LP+LK far more often than in the standard mix.
	CHECK(Holding(Play(BotProfile::Throws, 4), 0, pad::kLP | pad::kLK) > 2 * Holding(Play(BotProfile::Standard, 4), 0, pad::kLP | pad::kLK));
	// Taunt: HP+HK about every second, and nothing else holds both.
	CHECK(Holding(Play(BotProfile::Taunt, 4), 0, pad::kHP | pad::kHK) >= kFrames / 60);
	// Corner: side 1 holds right (back, from the right) and never presses a button; side 0 mostly walks right.
	const auto corner = Play(BotProfile::Corner, 4);
	CHECK(Holding(corner, 1, pad::kRight) == kFrames);
	CHECK(Holding(corner, 0, pad::kRight) > kFrames / 2);
}

void TheProfilesAreNamed() {
	for (const BotProfile profile : kAll) CHECK(sfxt::lab::ParseBotProfile(sfxt::lab::Name(profile)) == profile);
	CHECK(!sfxt::lab::ParseBotProfile("mash"));
	CHECK(!sfxt::lab::ParseBotProfile("mix"));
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
	                                              {"SFXT_LAB_SLOTS", "5"},
	                                              {"SFXT_LAB_FRAMES", "2"},
	                                              {"SFXT_LAB_FRAME_DUMPS", "900-905,7"},
	                                              {"SFXT_LAB_STREAM", "2900,120"}}),
	                                         &why);
	CHECK(o.has_value());
	CHECK_EQ(o->distance, 8);
	CHECK_EQ(o->scheduleSeed, 1234u);
	CHECK(o->mispredict && o->x1 && !o->keepBytes && !o->dev.soundLines);
	CHECK(o->bot == BotProfile::Tags && o->botSeed == 9u);
	CHECK_EQ(o->battleSeed, 0x12ABu);
	CHECK(o->discoverAt == std::vector<int>({60, 600}));
	CHECK(o->Shoots(100) && o->Shoots(102) && o->Shoots(200) && !o->Shoots(103) && !o->Shoots(99));
	CHECK_EQ(o->hitchMs, 20.0);
	CHECK_EQ(o->dev.frameRecord, 2);
	CHECK(o->dev.frameDumps == (std::vector<std::pair<int, int>>{{900, 905}, {7, 7}}));
	CHECK(o->stream && o->stream->frame == 2900 && o->stream->count == 120);
	const auto reference = sfxt::lab::ReadLabOptions(Env({{"SFXT_SYNCTEST", "0"}}), &why);
	CHECK(o->botSlots == 5);
	CHECK(reference && reference->distance == 0 && reference->battleSeed == 0x5EED0000u && reference->bot == BotProfile::Standard);
	CHECK(reference->botSlots == 0x0F);
	CHECK(reference->dev.frameRecord == 0 && reference->dev.frameDumps.empty());
}

void BadSwitchesAreRefused() {
	for (const auto& [name, value] : std::vector<std::pair<std::string, std::string>>{
	         {"SFXT_SYNCTEST", "9"}, {"SFXT_SYNCTEST", "x"}, {"SFXT_SYNCTEST", "0,mispredict"}, {"SFXT_SYNCTEST", "2,seed"},
	         {"SFXT_LAB_BOT", "mash"}, {"SFXT_LAB_SEED", "zz"}, {"SFXT_LAB_DISCOVER", "-1"}, {"SFXT_LAB_SHOTS", "5-3"},
	         {"SFXT_LAB_HITCH_MS", "0"}, {"SFXT_LAB_FRAMES", "3"}, {"SFXT_LAB_FRAME_DUMPS", "10-20"}, {"SFXT_LAB_STREAM", "5"},
	         {"SFXT_LAB_STREAM", "5,0"}, {"SFXT_LAB_SLOTS", "0"}, {"SFXT_LAB_SLOTS", "16"}}) {
		std::map<std::string, std::string> values{{"SFXT_SYNCTEST", "1"}};
		values[name] = value;
		std::string why;
		CHECK(!sfxt::lab::ReadLabOptions(Env(values), &why));
		CHECK(why.find(name) != std::string::npos);
	}
}

// The switches a room's match and the frame pump read: one parser, typed values; one not understood stays off and is named.
void TheDevSwitchesReadAsDocumented() {
	std::string why;
	const sfxt::lab::DevSwitches none = sfxt::lab::ReadDevSwitches(Env({}), &why);
	CHECK(why.empty() && !none.netplayBot && none.frameRecord == 0 && none.presentProbe == 0 && !none.soundLines && !none.fault &&
	      none.desyncFrom == -1);
	const sfxt::lab::DevSwitches d = sfxt::lab::ReadDevSwitches(Env({{"SFXT_NETPLAY_BOT", "mirror,0x10"},
	                                                                  {"SFXT_LAB_FRAMES", "1"},
	                                                                  {"SFXT_LAB_FRAME_DUMPS", "40-41"},
	                                                                  {"SFXT_PRESENT_PROBE", "2"},
	                                                                  {"SFXT_LAB_SOUND", "1"},
	                                                                  {"SFXT_DEV_FAULT", "purecall,5"},
	                                                                  {"SFXT_DEV_DESYNC", "600"}}),
	                                                             &why);
	CHECK(why.empty());
	CHECK(d.netplayBot && d.netplayBot->profile == BotProfile::Mirror && d.netplayBot->seed == 16u);
	CHECK(d.frameRecord == 1 && d.frameDumps == (std::vector<std::pair<int, int>>{{40, 41}}));
	CHECK(d.presentProbe == 2 && d.soundLines);
	CHECK(d.fault && d.fault->fault == sfxt::lab::DevFault::PureCall && d.fault->seconds == 5);
	CHECK(d.desyncFrom == 600 && d.desyncPart.empty());
	const sfxt::lab::DevSwitches motion = sfxt::lab::ReadDevSwitches(Env({{"SFXT_NETPLAY_BOT", "motion,901"}}), &why);
	CHECK(motion.netplayBot && motion.netplayBot->profile == BotProfile::Motion && motion.netplayBot->seed == 901u);
	const sfxt::lab::DevSwitches part = sfxt::lab::ReadDevSwitches(Env({{"SFXT_DEV_DESYNC", "900:E12 camera"}}), &why);
	CHECK(why.empty() && part.desyncFrom == 900 && part.desyncPart == "E12 camera");
	const sfxt::lab::DevSwitches noPart = sfxt::lab::ReadDevSwitches(Env({{"SFXT_DEV_DESYNC", "900:"}}), &why);
	CHECK(noPart.desyncFrom == -1 && noPart.desyncPart.empty() && why.find("SFXT_DEV_DESYNC") != std::string::npos);
	CHECK(sfxt::lab::ReadDevSwitches(Env({{"SFXT_DEV_FAULT", "hang"}}), &why).fault->seconds == 20);
	const sfxt::lab::DevSwitches bad = sfxt::lab::ReadDevSwitches(
		Env({{"SFXT_NETPLAY_BOT", "mash"}, {"SFXT_PRESENT_PROBE", "3"}, {"SFXT_DEV_FAULT", "boom"}, {"SFXT_LAB_SOUND", "1"},
		     {"SFXT_DEV_DESYNC", "-4"}}),
		&why);
	CHECK(!bad.netplayBot && bad.presentProbe == 0 && !bad.fault && bad.soundLines && bad.desyncFrom == -1);
	CHECK(why.find("SFXT_NETPLAY_BOT") != std::string::npos && why.find("SFXT_PRESENT_PROBE") != std::string::npos &&
	      why.find("SFXT_DEV_FAULT") != std::string::npos && why.find("SFXT_DEV_DESYNC") != std::string::npos);
}

} // namespace

// With each side's forward known, every Cross Art (MP+MK at the end of a double quarter circle) is pressed with that
// side's forward held, never backwards (qcb qcb + MP+MK is a Cross Assault); the choices of macro do not change.
void CrossArtsFaceTheSidesForward() {
	using sfxt::lab::Forward;
	LabBot aimed(BotProfile::CrossArts, 11), blind(BotProfile::CrossArts, 11);
	int crossArts = 0;
	for (int f = 0; f < kFrames; ++f) {
		const auto a = aimed.Next({Forward::Left, Forward::Right});
		const auto b = blind.Next();
		for (std::size_t slot = 0; slot < 2; ++slot) {
			const std::uint16_t turned = pad::kLeft | pad::kRight;
			CHECK_EQ(a[slot] & ~turned, b[slot] & ~turned); // the same buttons and verticals, frame for frame
			const bool crossArt = (a[slot] & pad::kTag) == pad::kTag && (a[slot] & turned) != 0;
			if (!crossArt) continue;
			++crossArts;
			CHECK_EQ(a[slot] & turned, slot == 0 ? pad::kLeft : pad::kRight);
		}
	}
	CHECK(crossArts > 100);
}

// A room match's bot (lab/NetplayBot): the battle that owns it says when a battle begins; battle n plays the seed moved on
// by n - 1 steps, and a frame asked again gets the same pad.
void TheNetplayBotStartsEachBattleOnItsOwnSeed() {
	const auto bot = sfxt::lab::MakeNetplayBot({BotProfile::Standard, 5});
	bot->BeginBattle(sfxt::game::SidePlayers::One);
	LabBot first(BotProfile::Standard, 5);
	std::vector<std::uint16_t> firstPads;
	for (int f = 0; f < 200; ++f) {
		firstPads.push_back(bot->PadFor(1, f));
		CHECK_EQ(firstPads.back(), first.Next()[1]);
		CHECK_EQ(bot->PadFor(1, f), firstPads.back()); // a stalled step asks again
	}
	bot->BeginBattle(sfxt::game::SidePlayers::One);
	LabBot second(BotProfile::Standard, 5 + LabBot::kBattleSeedStep);
	bool differs = false;
	for (int f = 0; f < 200; ++f) {
		const std::uint16_t pad = bot->PadFor(1, f);
		CHECK_EQ(pad, second.Next()[1]);
		differs = differs || pad != firstPads[static_cast<std::size_t>(f)];
	}
	CHECK(differs);
}

int main() {
	TheSameSeedPlaysTheSameBattle();
	CrossArtsFaceTheSidesForward();
	TheNetplayBotStartsEachBattleOnItsOwnSeed();
	TheTwoSlotsPlayDifferently();
	IdlePlaysNothing();
	MirrorPlaysTheTurnedPad();
	FourSlotsPlayTwoASide();
	MotionPlaysTheGroundedMovesInCycle();
	EveryPadIsAButtonWord();
	EachProfilePlaysWhatItIsFor();
	OnlyPandoraAndCrossArtsPressThePairAfterADown();
	TheProfilesAreNamed();
	TheSwitchesReadAsDocumented();
	BadSwitchesAreRefused();
	TheDevSwitchesReadAsDocumented();
	return 0;
}
