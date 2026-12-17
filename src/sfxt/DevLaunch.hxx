#pragma once
// The developer's Versus: a game::BattleLaunch from switches, for one copy (the lab, acceptance runs) or the F9 pair
// (docs/guides/DEV_SWITCHES.md), and the harness's presses. A lab build's only. It goes through the same VersusLaunch
// and MenuFlow a room's match does.
//   SFXT_FORCE_PICKS="RYU/1/1,KEN,KAZ,JIN"  side 1 point, partner, side 2 point, partner; "/costume/colour" from 1, as
//                                            the game's request counts them (a guest has costume 1 only);
//                                            colour 2 takes a fourth number, the palette value of every cluster ("RYU/1/2/5")
//   SFXT_FORCE_STAGE="ELV/0"                 stage code and floor (from 0); default UWZ/0
//   SFXT_FORCE_RULES="3/99"                  rounds and round seconds; default 3/99
//   SFXT_FORCE_SEED=5eed0000                 the fighters' seed base, hex; default 5eed0000
// The launch is armed whenever the main menu is in front: the next Versus, whether the player enters it from the menu
// or the harness asks for it, is that match. <data dir>\command.txt (written by a harness, taken within a quarter
// second): "versus" enters Versus from the main menu with no pad press, "leave" leaves the battle for the main menu.

#include <cstdint>
#include <optional>
#include <string_view>

namespace sfxt::devlaunch {

// SFXT_PRESS=1 enables unattended press.txt and menu.txt polling (exact "1", not mere presence).
constexpr bool PressSwitchEnabled(std::string_view value) {
	return value == "1";
}
inline bool PressSwitchEnabled(const char* env) {
	return env && PressSwitchEnabled(std::string_view(env));
}
// Shared process-wide check for SFXT_PRESS=1.
bool PressEnabled();

// Valid sf4e::ui::MenuInput::Button bits: Up 1, Down 2, Left 4, Right 8, Select (confirm) 0x10,
// Back (MK on pad) 0x20, Start 0x40, Fighter 0x80, Options 0x100, Chat 0x200, Leave 0x400,
// PrevTab 0x800, NextTab 0x1000, Describe 0x2000.
inline constexpr unsigned kMenuPressMask = 0x3FFFu;

// Parses a trimmed hex button mask from press.txt or menu.txt (optional 0x prefix). Rejects empty text,
// signs, trailing garbage, overflow, zero (unless allowZero), and any bit outside allowedMask.
constexpr std::optional<std::uint32_t> ParseHexMask(std::string_view text, std::uint32_t allowedMask = 0xFFFFFFFFu,
                                                    bool allowZero = true) {
	const auto isSpace = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
	while (!text.empty() && isSpace(text.front())) text.remove_prefix(1);
	while (!text.empty() && isSpace(text.back())) text.remove_suffix(1);
	if (text.size() >= 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) text.remove_prefix(2);
	if (text.empty()) return std::nullopt;
	std::uint32_t value = 0;
	for (const char c : text) {
		std::uint32_t digit = 0;
		if (c >= '0' && c <= '9') digit = static_cast<std::uint32_t>(c - '0');
		else if (c >= 'a' && c <= 'f') digit = static_cast<std::uint32_t>(c - 'a' + 10);
		else if (c >= 'A' && c <= 'F') digit = static_cast<std::uint32_t>(c - 'A' + 10);
		else return std::nullopt;
		if (value > (0xFFFFFFFFu >> 4)) return std::nullopt;
		value = (value << 4) | digit;
	}
	if (!allowZero && value == 0) return std::nullopt;
	if ((value & ~allowedMask) != 0) return std::nullopt;
	return value;
}

constexpr std::optional<unsigned> ParseMenuPressMask(std::string_view text) {
	const std::optional<std::uint32_t> mask = ParseHexMask(text, kMenuPressMask, false);
	if (!mask) return std::nullopt;
	return static_cast<unsigned>(*mask);
}

// Reads the switches, once (DllMain): true when SFXT_FORCE_PICKS names a match.
bool Configure();

// Every pad update, on the game thread.
void Frame();

// The menu pads' update (Match's SetMenuPadDevelopment, a lab build's): SFXT_PRESS=1's press (a hex button mask written
// to <data dir>\press.txt, held on pad 0 for 6 frames), then Frame. `entries`: the 4 menu pad entries of 14 words.
void PadFrame(unsigned long* entries);

// A menu.txt press for Ember's menu alone (MenuInput::Button bits, one frame), active only when SFXT_PRESS=1.
unsigned MenuPress();

} // namespace sfxt::devlaunch
