#pragma once

#include <cstddef>
#include <cstdint>

#include "../game/BattleAddresses.hxx"

// Where the PS3/Vita guest characters' patches go, per SFTK.exe build (GUESTS, Guests.hxx): plain data (GuestSites.cxx),
// for the build game::RunningExe names. VAs at the preferred base 0x400000 (Rebase them). No Windows or game includes:
// the unit tests read it as plain data.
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
	// F1, the online index: the fighter code table (55 const char*, Sites::codeTable) holds the "UKN" string
	// at each guest's index; the patch points the entry at the exe's own string for that code.
	uintptr_t codeTable, unknownCode;
	uintptr_t codeStrings[kGuestCount];
	uint8_t codeIndex[kGuestCount];
	// F1/F2, the character list and the select screens: one- to six-byte changes that switch off the PC port's code
	// that hides the guests.
	const Site* select;
	size_t selectCount;
	// F5, the props (battle load): in the fighter factory 0x8C6560, the two instructions after its local copy of the
	// fighter code (a std::string at [ebp-34h]) is made, before the class compares (propRemap, 7 bytes: `mov byte
	// [ebp-4], 1Fh; mov esi, [ebp-24h]`), and its call of CDY's UniqueControlComponent constructor (propCtorCall,
	// `call cdyCtor`, stdcall memory -> object). CDY's component vftable, and its slots 18 (cdyVf18, which places the
	// prop item through optionPlace, thiscall this, a2, bone, float4*, float4*), 30 (glowVf30, thiscall this, a2 ->
	// a2) and 37 (glowVf37, returns 0), checked before the copies replace them.
	Site propRemap, propCtorCall;
	uintptr_t cdyCtor, cdyVftable, cdyVf18, optionPlace, glowVf30, glowVf37;
	// F3, the battle load: the fighter factory's blanking of Mega Man's and Pac-Man's codes, and the regulation file
	// check's "required" for their .bac/.bcm/.eff.bac.
	const Site* load;
	size_t loadCount;
	// F6, Mega Man's gun in the menus: in the customize preview's component pick 0xB08E00, the three instructions after
	// its code copy (a std::string at [ebp-2Ch]) is made (menuGun, 9 bytes: `push 3; mov byte [ebp-4], 0Dh; mov eax,
	// [ebp-1Ch]`).
	Site menuGun;
	// F7, Pac-Man's model. bonesBlendCall: in the fighter's motion update 0x8E1BA0 (ebx = its ActionComponent + 0x5C0,
	// "the motion"), the call of the pose blend poseBlend (5 bytes, `call poseBlend`); bonesMissing: in the pose to
	// bone-matrix copy 0x787F20 (edi the model instance, ebx the 64-byte matrix, [ebp-10h] the source pose), the
	// "bone not found" branch (15 bytes: `mov dword [ebx], 0; mov dword [ebx+4], 0; jmp +12h`). textureAliases: in the
	// model's texture alias list 0xB0AB0F (16 bytes: `lea edx, [esp+684h]; push edx; lea eax, [esp+0D8h]; push eax`),
	// the pushes of the local array's end and begin. cache: the resource cache's reuse tests. bonesMissingDone: where
	// the branch's `jmp +12h` goes (the loop step, past the found bone's memcpy at va + size).
	Site bonesBlendCall, bonesMissing, textureAliases;
	uintptr_t poseBlend, bonesMissingDone;
	const Site* cache;
	size_t cacheCount;
	// F8, arcade and presentation (Mega Man, Pac-Man). story: the story team ids of the code -> id map 0xBD8C40 (11 and
	// 25 in place of 1). storyTeamsCall: in the story code 0x7D2CD0, the call of the map build storyTeamsBuild (stdcall
	// map, begin, end of 32-byte {id, std::string code} entries; 5 bytes). demoOverlay: the imm32s of the arcade demo
	// overlay's file names (ActorFactory@DemoOverlay@HUD vf1 the .emz, vf5 the .gfx) for overlay 2, `""` (emptyString);
	// vsMusic: the VS music table's entries 1 (Mega Man) and 2 (Pac-Man), both vsMusicDefault.
	const Site* story;
	size_t storyCount;
	Site storyTeamsCall;
	uintptr_t storyTeamsBuild;
	uintptr_t demoOverlay[2], emptyString;
	uintptr_t vsMusic[2], vsMusicDefault;
};

// The sites of a build; null for one they are not ported to (Steam).
const Sites* SitesFor(game::ExeBuild build);

} // namespace sfxt::guests
