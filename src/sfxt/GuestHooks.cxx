// The guest characters in the running game (Guests.hxx): each feature's writes, its I10 line, and the state the
// room's fingerprint reads.
#include <windows.h>

#include <cstdlib>
#include <string>

#include "Guests.hxx"
#include "Sfxt.hxx"
#include "patch/Redirect.hxx"

namespace sfxt::guests {
namespace {

// The guests whose every feature this build of the sidecar makes.
constexpr uint8_t kSupported = 1 << kMGM | 1 << kPCM | 1 << kWHC | 1 << kBLC | 1 << kCMG;

struct Feature {
	const char* name;
	std::vector<Write> writes;
};
std::vector<Feature> g_features; // the ones that went in, for Restore
State g_state = State::Off;
uint8_t g_playable;

bool Exists(const char* relative) {
	static const std::wstring game = patch::GameFolder();
	if (game.empty()) return false;
	std::wstring path = game + L'\\';
	for (const char* c = relative; *c; ++c) path += static_cast<wchar_t>(*c);
	// Through the patch overlay's hooks (attached before this runs), so a file only the overlay holds counts.
	const DWORD attributes = GetFileAttributesW(path.c_str());
	return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}

std::string Codes(uint8_t mask) {
	std::string codes;
	for (uint8_t g = 0; g < kGuestCount; ++g)
		if (mask >> g & 1) codes += (codes.empty() ? "" : " ") + std::string(kCodes[g]);
	return codes.empty() ? "none" : codes;
}

// One feature: in whole, or not at all, with its line. False when it met other bytes or could not write.
bool Install(const char* name, std::vector<Write> writes, uint8_t mask, uintptr_t base) {
	if (writes.empty()) {
		Log("sidecar: guests: %s off (the game's strings are not where the Community build has them)", name);
		return false;
	}
	size_t bad = 0;
	const Outcome outcome = WriteAll(writes, &bad);
	if (outcome != Outcome::On) {
		Log("sidecar: guests: %s off (0x%X %s)", name,
		    static_cast<unsigned>(reinterpret_cast<uintptr_t>(writes[bad].at) - base + 0x400000),
		    outcome == Outcome::Unknown ? "holds other bytes: nothing written" : "could not be made writable: put back");
		return false;
	}
	Log("sidecar: guests: %s on (%s, %zu sites)", name, Codes(mask).c_str(), writes.size());
	g_features.push_back({name, std::move(writes)});
	return true;
}

// F5, the props. The factory's code copy is remapped right before its class compares (Remap, from PropRemapStub);
// the flags it leaves are taken by CDY's constructor call of the same factory run (CdyComponent), which gives a guest's
// component one of the two copies of CDY's vftable. Nothing here outlives that one call: the flags are cleared by the
// next remap and by the constructor, and the copies are constants once Apply made them, before any battle (a fighter
// built with one keeps it, so GGPO's saves never see one change).
PropFlags g_props;
uint8_t g_propGuests;
uintptr_t g_remapBack;
using CtorFn = void*(__stdcall*)(void* memory);
CtorFn g_cdyCtor;
using PlaceFn = void(__thiscall*)(void* self, void* a2, int bone, const float* axis, const float* axis2);
PlaceFn g_optionPlace;
using GlowFn = void*(__thiscall*)(void* self, uint8_t* a2);
GlowFn g_glow;
const void* g_unflippedVftable[kVftableCopy];
const void* g_coleVftable[kVftableCopy];

void __cdecl Remap(uint8_t* code) {
	g_props = RemapCode(code, g_propGuests);
}

__declspec(naked) void PropRemapStub() {
	__asm {
		pushad
		pushfd
		lea eax, [ebp-34h] // the factory's copy of the fighter code
		push eax
		call Remap
		add esp, 4
		popfd
		popad
		mov byte ptr [ebp-4], 1Fh // the two instructions the jump replaced
		mov esi, [ebp-24h]
		jmp dword ptr [g_remapBack]
	}
}

void* __stdcall CdyComponent(void* memory) {
	void** object = static_cast<void**>(g_cdyCtor(memory));
	if (object && g_props.cole) *object = &g_coleVftable[1];
	else if (object && g_props.unflipped) *object = &g_unflippedVftable[1];
	g_props = {};
	return object;
}

// The fan and the bat: CDY's vf18 places the item on option bone 22 with its axis flip; these keep it as drawn.
void __fastcall UnflippedPlace(void* self, void*, void* a2) {
	g_optionPlace(self, a2, kPropBone, kUnflipped, kUnflipped);
}

// Cole's amp: CDY's vf30 pulse first, then the glow while the component's timer (+0x58) runs; vf37 says it runs.
// Both read the component and write only a2's parameters, as the module's do.
void* __fastcall ColeGlowHook(void* self, void*, uint8_t* a2) {
	const int timer = *reinterpret_cast<const int*>(static_cast<const uint8_t*>(self) + 0x58);
	void* result = g_glow(self, a2);
	if (timer > 0) {
		float* glow = reinterpret_cast<float*>(a2 + 0x3C0);
		glow[0] = ColeGlow(glow[0]);
		glow[1] = kColeGlowY;
		glow[2] = kColeGlowZ;
	}
	return result;
}
int __fastcall ColeGlowing(void* self, void*) {
	return *reinterpret_cast<const int*>(static_cast<const uint8_t*>(self) + 0x58) > 0;
}

// F6, Mega Man's gun on his menu model: the customize preview's code copy, as the props' remap.
uint8_t g_menuGuests;
uintptr_t g_menuGunBack;

void __cdecl MenuGun(uint8_t* code) {
	MenuGunCode(code, g_menuGuests);
}

__declspec(naked) void MenuGunStub() {
	__asm {
		pushad
		pushfd
		lea eax, [ebp-2Ch] // the preview's copy of the fighter code
		push eax
		call MenuGun
		add esp, 4
		popfd
		popad
		push 3 // the three instructions the jump replaced
		mov byte ptr [ebp-4], 0Dh
		mov eax, [ebp-1Ch]
		jmp dword ptr [g_menuGunBack]
	}
}

constexpr size_t kPlaceSlot = 18, kGlowSlot = 30, kGlowingSlot = 37;

bool InstallProps(const Sites& sites, uint8_t mask, uintptr_t base) {
	const auto* cdy = reinterpret_cast<const void* const*>(Rebase(sites.cdyVftable));
	const struct {
		size_t slot;
		uintptr_t va;
	} slots[] = {{kPlaceSlot, sites.cdyVf18}, {kGlowSlot, sites.glowVf30}, {kGlowingSlot, sites.glowVf37}};
	for (const auto& s : slots)
		if (reinterpret_cast<uintptr_t>(cdy[s.slot]) != Rebase(s.va)) {
			Log("sidecar: guests: props off (CDY's component vftable slot %zu is not 0x%X)", s.slot, static_cast<unsigned>(s.va));
			return false;
		}
	CopyVftable(cdy, g_unflippedVftable);
	g_unflippedVftable[1 + kPlaceSlot] = reinterpret_cast<const void*>(UnflippedPlace);
	CopyVftable(cdy, g_coleVftable);
	g_coleVftable[1 + kGlowSlot] = reinterpret_cast<const void*>(ColeGlowHook);
	g_coleVftable[1 + kGlowingSlot] = reinterpret_cast<const void*>(ColeGlowing);
	g_cdyCtor = reinterpret_cast<CtorFn>(Rebase(sites.cdyCtor));
	g_optionPlace = reinterpret_cast<PlaceFn>(Rebase(sites.optionPlace));
	g_glow = reinterpret_cast<GlowFn>(Rebase(sites.glowVf30));
	g_remapBack = Rebase(sites.propRemap.va + sites.propRemap.size);
	g_propGuests = mask;
	// Both or neither: the remap's flags are only taken by the constructor call.
	if (!Install("props", {HookWrite(sites.propRemap, base, reinterpret_cast<const void*>(PropRemapStub)),
	                       HookWrite(sites.propCtorCall, base, reinterpret_cast<const void*>(CdyComponent), true)},
	             mask, base))
		return false;
	// The component's IMementoable is its +0x18 (the second vftable, which the copies leave alone), as CDY's.
	AddMementoable(reinterpret_cast<uintptr_t>(&g_unflippedVftable[1]), 0x18);
	AddMementoable(reinterpret_cast<uintptr_t>(&g_coleVftable[1]), 0x18);
	return true;
}

} // namespace

State CurrentState() {
	return g_state;
}

uint8_t Playable() {
	return g_playable;
}

void Apply(const OnlineBuild& build) {
	if (!build.guests) return Log("sidecar: guests: off (not ported to the %s build)", build.name);
	if (const char* env = getenv("SFXT_GUESTS"); env && !atoi(env))
		return Log("sidecar: guests: off (SFXT_GUESTS=0)");
	const Sites& sites = *build.guests;
	const uintptr_t base = Rebase(0x400000);
	const uint8_t present = PresentGuests(Exists);
	if (!present) return Log("sidecar: guests: off (no guest's data in the game folder or the patch)");
	const uint8_t mask = present & kSupported;
	if (!mask) return Log("sidecar: guests: off (data only for %s, which this Ember does not make playable)", Codes(present).c_str());
	bool ok = Install("codes", CodeWrites(sites, mask, base), mask, base);
	ok &= Install("select", SiteWrites(sites.select, sites.selectCount, mask, base), mask, base);
	ok &= InstallProps(sites, mask, base);
	// Mega Man and Pac-Man load only with the factory's blanking and the "Missing:" check off; their integrity entries
	// (the PC data's checksums) are Sidecar.cxx's IntegrityHook's, which lets every guest's files through.
	if (mask & (1 << kMGM | 1 << kPCM))
		ok &= Install("load", SiteWrites(sites.load, sites.loadCount, mask, base), mask & (1 << kMGM | 1 << kPCM), base);
	if (mask >> kMGM & 1) {
		g_menuGuests = mask;
		g_menuGunBack = Rebase(sites.menuGun.va + sites.menuGun.size);
		ok &= Install("menu gun", {HookWrite(sites.menuGun, base, reinterpret_cast<const void*>(MenuGunStub))}, 1 << kMGM, base);
	}
	g_state = ok ? State::On : State::Failed;
	g_playable = ok ? mask : 0;
}

void Restore() {
	for (size_t i = g_features.size(); i--;) UndoAll(g_features[i].writes);
	g_features.clear();
}

} // namespace sfxt::guests
