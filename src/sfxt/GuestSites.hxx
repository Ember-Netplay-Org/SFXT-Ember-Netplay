#pragma once

#include <cstddef>
#include <cstdint>

// Where the PS3/Vita guest characters' patches go, per SFTK.exe build (GUESTS, Guests.hxx): plain data, the column
// OnlineBuild::guests points at. VAs at the preferred base 0x400000 (Rebase them). No Windows or game includes: the
// unit tests read it as plain data.
namespace sfxt::guests {

// The five, in the order the Complete PC Fix's data and its module list them (bit i of a guest mask).
enum Guest : uint8_t { kMGM, kPCM, kWHC, kBLC, kCMG, kGuestCount };
constexpr const char* kCodes[kGuestCount] = {"MGM", "PCM", "WHC", "BLC", "CMG"};
constexpr uint8_t kAnyGuest = 0xFF; // a site every guest needs, there once any guest's data is
constexpr size_t kMaxSiteBytes = 16;

// One run of game bytes: what the build holds there, and what the patch makes of it (`patched` is empty for a hook
// site, whose jump the sidecar writes to its own code).
struct Site {
	uintptr_t va;
	uint8_t guest; // the Guest it is for, or kAnyGuest
	uint8_t size;
	uint8_t orig[kMaxSiteBytes];
	uint8_t patched[kMaxSiteBytes];
};

struct Sites {
	// F1, the online index: the fighter code table (55 const char*, OnlineBuild::charaCodes) holds the "UKN" string
	// at each guest's index; the patch points the entry at the exe's own string for that code.
	uintptr_t codeTable, unknownCode;
	uintptr_t codeStrings[kGuestCount];
	uint8_t codeIndex[kGuestCount];
	// F1/F2, the character list and the select screens: one- to six-byte changes that switch off the PC port's code
	// that hides the guests.
	const Site* select;
	size_t selectCount;
};

} // namespace sfxt::guests
