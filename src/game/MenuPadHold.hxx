#pragma once

// Who has the game's menu pads (moved from Match.cxx's pad update hook): the pad manager refreshes its four menu pad
// entries once a frame, and the game's menus read them afterwards. While an owner holds them, the menus see no button (the
// devices stay as they are); once it lets go, every button stays hidden until all of them are up, so the press that
// closed Ember's menu is not also the game menu's. The keyboard is one of the pad manager's devices, so its menu presses
// are held with the pads. Game thread. Includes: the C++ library alone.

#include <cstddef>
#include <cstdint>

namespace sfxt::game {

// The pad manager's menu pad entries (Community v1.1 pad log, SFXT_PAD_LOG=1): four of 56 bytes, dword 0 the device
// (-1 none), 1 held, 2 pressed this frame, 3 released, 4 pressed with key repeat.
constexpr int kMenuPads = 4;
constexpr std::size_t kMenuPadEntryBytes = 56;
constexpr std::size_t kMenuPadEntryWords = kMenuPadEntryBytes / 4;
constexpr std::size_t kMenuPadDeviceWord = 0;
constexpr std::size_t kMenuPadHeldWord = 1;
constexpr std::size_t kMenuPadPressedWord = 2;
constexpr std::size_t kMenuPadReleasedWord = 3;
constexpr std::size_t kMenuPadRepeatWord = 4;
// The menu pads' Start bit (pause in a battle; the pad log).
constexpr std::uint32_t kMenuPadStartButton = 0x4000;

// True when any connected menu pad (device >= 0) carries a fresh Start press this frame (word 2 only: ignores
// disconnected pads, held word 1, released word 3 and key-repeat word 4). Pure.
constexpr bool FreshStartPressed(const std::uint32_t* entries) {
	if (!entries) return false;
	for (int pad = 0; pad < kMenuPads; ++pad) {
		const std::uint32_t* entry = entries + static_cast<std::size_t>(pad) * kMenuPadEntryWords;
		if (static_cast<std::int32_t>(entry[kMenuPadDeviceWord]) >= 0 && (entry[kMenuPadPressedWord] & kMenuPadStartButton))
			return true;
	}
	return false;
}

// Asked once per pad update, after the pad manager's and before any menu reads the entries: true holds the pads.
using MenuPadOwner = bool (*)();

// The owner; null lets the pads go (with the release rule above).
void SetMenuPadOwner(MenuPadOwner owner);

// The pad manager's update has filled `entries` (its four menu pads): the owner is asked, and a hold clears every
// button word. Returns whether the menus see no button this frame.
bool ApplyMenuPadHold(std::uint32_t* entries);

} // namespace sfxt::game
