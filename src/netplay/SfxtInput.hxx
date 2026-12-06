#pragma once

// The input GGPO carries for one playing machine per frame, and what one frame
// gives the battle (docs/design/EMBER_ROLLBACK_CORE.md section 4.6).
//
// GGPO players are machines, not fighters: GGPO matches endpoints by address.
// This slice is 1v1 on two machines, so machine p's pad[0] is the battle's
// director slot p and pad[1] stays 0 (2v2 on two machines will use it). The
// battle's pad word is 32-bit but its values fit in 16 (the native wire cut it
// to 16 too, R29), so the game masks its local read before it is sent.
//
// `prompt` carries the machine's prompt bits beside the pads: the library's
// rematch bits, and this app's intro-skip request (kPromptSkipIntro). They
// travel with the frame so both machines see them on the same frame, and they
// never reach the game: GameInputs clears them. The intro-skip bit does reach
// the simulation, as the battle's own intro skip decision (BattleFrame below,
// game/battle/IntroSkip): the intro's frames are frames the game ignores, so
// the decision waits out GGPO's prediction window before it can skip.

#include <array>
#include <cstddef>
#include <cstdint>

namespace sfxt::netplay {

struct SfxtInput {
	std::uint16_t pad[2] = {};
	std::uint32_t prompt = 0;
	bool operator==(const SfxtInput&) const = default;
};

// The room's fixed GGPO input size: sf4e::session::GgpoInputBytes
// (session/MatchAuthority.hxx). This layer may not include the library's
// session/ headers (section 4.1), so ember/RoomBattle.cxx asserts the two equal.
constexpr std::size_t kGgpoInputBytes = 8;
static_assert(sizeof(SfxtInput) == kGgpoInputBytes, "one machine's input is the room's GGPO input size");

// Playing machines in one GGPO session. This slice: 1v1.
constexpr int kMaxMachines = 2;

// Every machine's input for one frame, indexed by GGPO player (0 = P1), laid
// out as ggpo_synchronize_input writes it.
struct FrameInputs {
	std::array<SfxtInput, kMaxMachines> machine{};
	bool operator==(const FrameInputs&) const = default;
};
static_assert(sizeof(FrameInputs) == kMaxMachines * kGgpoInputBytes, "synchronize_input writes one input per machine");

// This machine's player asks for the fight's intro to be skipped. Ember's
// battles mask Start (a pause on one machine alone desynchronises netplay), so
// the request travels here instead, beside the pads; the game's own intro skip
// check answers from it (game/battle/IntroSkip). The ask is sticky: it carries
// the frame the player asked on (the session's Frame(), low 16 bits) from then
// until the first fight frame, so every frame's copy of it names the same ask.
constexpr std::uint32_t kPromptSkipIntro = 1u << 0;
constexpr unsigned kPromptSkipStampShift = 8;
constexpr std::uint32_t kPromptSkipStampMask = 0xFFFFu << kPromptSkipStampShift;

// This machine's prompt while its player asks: the bit and the ask's frame.
constexpr std::uint32_t SkipIntroPrompt(std::uint32_t askedFrame)
{
	return kPromptSkipIntro | ((askedFrame & 0xFFFFu) << kPromptSkipStampShift);
}

constexpr std::uint16_t SkipIntroStamp(const SfxtInput& input)
{
	return static_cast<std::uint16_t>((input.prompt & kPromptSkipStampMask) >> kPromptSkipStampShift);
}

// GGPO's prediction window: p2p.cpp returns GGPO_ERRORCODE_PREDICTION_THRESHOLD
// instead of a frame when the peer is GGPO_MAX_PREDICTION_FRAMES behind
// (ggponet.h: 8), and the session stalls that frame. So at frame F each machine
// has received the other's real input for some frame >= F - 8, and since the
// ask is sticky that input carries the other's stamp. The skip waits this many
// frames past the LATER ask: the intro's frames are frames the game ignores,
// so a skip taken on a guess could never be rolled back, and waiting proves
// both stamps are real on both machines before any of them decides.
constexpr int kIntroSkipConfirmLag = 10;

// Whether every playing machine's player asked for the intro's skip. A frame
// from a single machine (an offline battle) has one decider.
constexpr bool IntroSkipAsked(const FrameInputs& inputs, int machines = kMaxMachines)
{
	for (int machine = 0; machine < machines; ++machine)
		if (!(inputs.machine[static_cast<std::size_t>(machine)].prompt & kPromptSkipIntro)) return false;
	return true;
}

// The decision `frame` plays with, from the frame's own synced inputs: both
// machines asked, and `frame` is kIntroSkipConfirmLag or more past the later of
// their asks. A predicted prompt is a copy of the machine's last real one, so
// its stamp is a real ask's; the prediction window above makes the wait
// sufficient for both machines to hold both stamps, and then they compute the
// same answer (see the test's predicted-copy case). The arithmetic wraps at
// 16 bits, as the stamp does.
constexpr bool IntroSkipDecision(const FrameInputs& inputs, int frame, int machines = kMaxMachines)
{
	if (!IntroSkipAsked(inputs, machines)) return false;
	std::uint16_t latest = 0;
	for (int machine = 0; machine < machines; ++machine) {
		const std::uint16_t stamp = SkipIntroStamp(inputs.machine[static_cast<std::size_t>(machine)]);
		if (stamp > latest) latest = stamp;
	}
	const std::uint16_t age = static_cast<std::uint16_t>(static_cast<std::uint16_t>(frame) - latest);
	return age >= static_cast<std::uint16_t>(kIntroSkipConfirmLag);
}

// What a frame gives the battle: the pads the game sees, and whether the frame
// skips the intro. The prompt bits never reach the pads; on a frame whose
// inputs the battle ignores (BattleGame::InputsIgnored) neither do the pads, so
// whatever the machines happened to send there, or GGPO guessed, cannot change
// the simulation. Every pass (live, rollback, synctest) goes through this, so a
// frame plays alike on each.
struct BattleFrame {
	FrameInputs inputs;
	bool introSkip = false;
	bool operator==(const BattleFrame&) const = default;
};

constexpr BattleFrame GameInputs(FrameInputs synced, bool inputsIgnored, bool introSkip = false)
{
	for (SfxtInput& input : synced.machine) {
		input.prompt = 0;
		if (inputsIgnored) input.pad[0] = input.pad[1] = 0;
	}
	return BattleFrame{synced, introSkip};
}

} // namespace sfxt::netplay
