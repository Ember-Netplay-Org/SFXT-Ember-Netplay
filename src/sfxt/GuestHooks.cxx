// The guest characters in the running game (Guests.hxx): each feature's writes, its I10 line, and the state the
// game data fingerprint (GameData.cxx) reads.
#include <windows.h>

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <string>

#include "Guests.hxx"
#include "Sfxt.hxx"
#include "patch/Redirect.hxx"

namespace sfxt::guests {
namespace {

// The guests whose every feature this build of the sidecar makes.
constexpr uint8_t kSupported = 1 << kMGM | 1 << kPCM | 1 << kWHC | 1 << kBLC | 1 << kCMG;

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
// built with one keeps it, so GGPO's saves never see one change). The factory's threads are not traced: the remap and
// the constructor call are one run of one function, so per-thread flags make that not matter.
thread_local PropFlags g_props;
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

// F7, Pac-Man's bones. The motion update's blend call (BlendStub, ebx the motion M) first notes M's aux pose under
// its body pose (Remember); the bone copy that follows in the same fighter step fills each bone the body pose leaves
// out from that aux pose (BoneStub -> FillBone). The store holds pointers the game owns for the whole battle and is
// rewritten for each fighter right before its copy reads it, every frame and every resimulated frame; BattleReset
// empties it, so no pointer of a battle (freed with it) is read in the next.
PoseStore g_poses;
SRWLOCK g_posesLock = SRWLOCK_INIT;
uintptr_t g_poseBlend, g_bonesBack;
// The checks' per-battle caches (Guests.hxx ReadableRanges, Verdicts), under one lock, emptied by BattleReset: the
// regions found readable, which motions are Pac-Man's, which skeletons are.
SRWLOCK g_cacheLock = SRWLOCK_INIT;
ReadableRanges g_readable;
Verdicts g_pacManMotions, g_pacManSkeletons, g_otherAux; // motions found Pac-Man's; skeletons; aux poses found another's

// What the checks cost this battle (review F-guests-3): VirtualQuery calls and the time in them, logged once per
// battle by LogBoneCost.
std::atomic<uint32_t> g_queries;
std::atomic<uint64_t> g_queryTicks;

// The module's check: committed, readable, not a guard page.
bool QueryRegion(const void* at, const void** begin, const void** end) {
	MEMORY_BASIC_INFORMATION info;
	LARGE_INTEGER t0, t1;
	QueryPerformanceCounter(&t0);
	const SIZE_T got = VirtualQuery(at, &info, sizeof info);
	QueryPerformanceCounter(&t1);
	g_queries.fetch_add(1, std::memory_order_relaxed);
	g_queryTicks.fetch_add(static_cast<uint64_t>(t1.QuadPart - t0.QuadPart), std::memory_order_relaxed);
	if (got != sizeof info || info.State != MEM_COMMIT || (info.Protect & PAGE_GUARD) ||
	    !(info.Protect & (PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE |
	                      PAGE_EXECUTE_WRITECOPY)))
		return false;
	*begin = info.BaseAddress;
	*end = static_cast<const uint8_t*>(info.BaseAddress) + info.RegionSize;
	return true;
}

// n bytes at `at` readable: once per region per battle.
bool Readable(const void* at, size_t n) {
	AcquireSRWLockExclusive(&g_cacheLock);
	const bool readable = CachedReadable(g_readable, at, n, QueryRegion);
	ReleaseSRWLockExclusive(&g_cacheLock);
	return readable;
}
bool Verdict(Verdicts& verdicts, const void* key, bool& verdict) {
	AcquireSRWLockExclusive(&g_cacheLock);
	const bool known = verdicts.Find(key, verdict);
	ReleaseSRWLockExclusive(&g_cacheLock);
	return known;
}
void Keep(Verdicts& verdicts, const void* key, bool verdict) {
	AcquireSRWLockExclusive(&g_cacheLock);
	verdicts.Set(key, verdict);
	ReleaseSRWLockExclusive(&g_cacheLock);
}
template <class T> T At(const void* base, size_t offset) {
	T v;
	memcpy(&v, static_cast<const uint8_t*>(base) + offset, sizeof v);
	return v;
}
// A pose record's pose: *(*(motion + offset)) for the layer lists, *(motion + offset) for the records inside it.
const uint8_t* LayerPose(const uint8_t* motion, size_t offset) {
	const auto* record = At<const uint8_t*>(motion, offset);
	return Readable(record, 4) ? At<const uint8_t*>(record, 0) : nullptr;
}

void __cdecl Remember(const uint8_t* motion) {
	const uint8_t* body = LayerPose(motion, 0x820);
	const uint8_t* aux = LayerPose(motion, 0x854);
	bool pacMan = false, known;
	// An aux pose found to be of another size is passed over (keyed by the pose measured, not the motion: a motion's
	// aux layer can change pose with the animation).
	if (body && aux && !(Verdict(g_otherAux, aux, known) && !known) && Readable(aux, 0x48)) {
		if (At<int>(aux, 0x44) != kPacManAuxBones) Keep(g_otherAux, aux, false);
		else if (Verdict(g_pacManMotions, motion, known) && known) pacMan = true;
		else {
			// One of the motion's 40 pose record pairs has Pac-Man's body pose.
			for (size_t k = 0; k < 40 && !pacMan; ++k)
				for (size_t j = 0; j < 2 && !pacMan; ++j) {
					const auto* pose = At<const uint8_t*>(motion, 52 * k + 20 * j);
					pacMan = reinterpret_cast<uintptr_t>(pose) >= 0x10000 && !(reinterpret_cast<uintptr_t>(pose) & 3) && Readable(pose, 0x48) &&
					         At<int>(pose, 0x44) == kPacManBodyBones;
				}
			if (pacMan) Keep(g_pacManMotions, motion, true);
		}
	}
	if (!body) return;
	AcquireSRWLockExclusive(&g_posesLock);
	g_poses.Set(body, pacMan ? aux : nullptr);
	ReleaseSRWLockExclusive(&g_posesLock);
}

__declspec(naked) void BlendStub() {
	__asm {
		pushad
		pushfd
		push ebx // the motion
		call Remember
		add esp, 4
		popfd
		popad
		jmp dword ptr [g_poseBlend] // the blend itself, returning to the update
	}
}

// Bone i of a skeleton is named at S + *(S + *(S + 0xC) + 4i).
bool BoneNamed(const uint8_t* skeleton, int bone, const char* name) {
	const uint32_t table = At<uint32_t>(skeleton, 0xC);
	if (!table || table > 0x400000 || !Readable(skeleton + table + 4 * bone, 4)) return false;
	const uint32_t offset = At<uint32_t>(skeleton + table, 4 * bone);
	const size_t n = strlen(name) + 1;
	return offset && Readable(skeleton + offset, n) && !memcmp(skeleton + offset, name, n);
}

void __cdecl FillBone(const uint8_t* model, uint8_t* matrix, const void* body) {
	static bool keyMissed;
	do {
		// The bone first (the model is the game's, in use by this copy): a bone the map has no source for, most of a
		// 238-bone model's, takes the game's zeros with no check at all.
		const auto* matrices = At<const uint8_t*>(model, 0x20);
		if (!matrices || matrix < matrices) break;
		const int source = BoneSource(static_cast<int>((matrix - matrices) >> 6));
		if (source < 0) break;
		const auto* resource = At<const uint8_t*>(model, 0x10);
		if (!Readable(resource, 8)) break;
		const auto* skeleton = At<const uint8_t*>(resource, 4);
		bool pacMan;
		if (!Verdict(g_pacManSkeletons, skeleton, pacMan)) {
			if (!Readable(skeleton, 64)) break;
			pacMan = BoneNamed(skeleton, kPacManArmBone, "PLArm1") && BoneNamed(skeleton, kPacManWaistBone, "PCM_waist");
			Keep(g_pacManSkeletons, skeleton, pacMan); // another 238-bone model's skeleton is not checked again
		}
		if (!pacMan) break;
		AcquireSRWLockShared(&g_posesLock);
		const auto* aux = static_cast<const uint8_t*>(g_poses.Find(body));
		if (!aux && (aux = static_cast<const uint8_t*>(g_poses.Last())) && !keyMissed) {
			keyMissed = true;
			Log("sidecar: guests: bones: a Pac-Man model's pose was not one a motion update noted: the last Pac-Man pose fills it");
		}
		ReleaseSRWLockShared(&g_posesLock);
		if (!aux || !Readable(aux, 0x48) || At<int>(aux, 0x44) != kPacManAuxBones) break;
		const auto* table = At<const uint8_t*>(aux, 0x2C); // {base, count, stride}
		if (!Readable(table, 12)) break;
		const auto* rows = At<const uint8_t*>(table, 0);
		const int count = At<int>(table, 4), stride = At<int>(table, 8);
		if (!rows || source >= count || stride < 4) break;
		const uint8_t* from = rows + 16 * source * stride;
		if (!Readable(from, 64)) break;
		memcpy(matrix, from, 64);
		return;
	} while (false);
	memset(matrix, 0, 8); // what the game's branch writes
}

__declspec(naked) void BoneStub() {
	__asm {
		cmp dword ptr [edi+44h], 0EEh // only a 238-bone model can be Pac-Man's
		jne stock
		pushad
		pushfd
		push dword ptr [ebp-10h] // the pose being copied
		push ebx                 // the bone's matrix
		push edi                 // the model
		call FillBone
		add esp, 12
		popfd
		popad
		jmp dword ptr [g_bonesBack]
	stock:
		mov dword ptr [ebx], 0
		mov dword ptr [ebx+4], 0
		jmp dword ptr [g_bonesBack]
	}
}

// F7, the alias list: Ember's 46 entries in place of the function's local 26 (which it still builds and destroys).
uint8_t g_aliases[kAliases][kAliasEntry];
const uint8_t* g_aliasesBegin = g_aliases[0];
const uint8_t* g_aliasesEnd = g_aliases[kAliases];
uintptr_t g_aliasesBack;
__declspec(naked) void AliasStub() {
	__asm {
		push dword ptr [g_aliasesEnd] // the end, then the begin, as the two pushes did
		push dword ptr [g_aliasesBegin]
		jmp dword ptr [g_aliasesBack]
	}
}

// F8, the story teams: the game's range with Mega Man's and Pac-Man's entries added, built from a copy on the stack
// (the map copies what it keeps).
using StoryBuildFn = void*(__stdcall*)(void* map, const uint8_t* begin, const uint8_t* end);
StoryBuildFn g_storyBuild;
uint8_t g_storyGuests;
void* __stdcall StoryTeamsHook(void* map, const uint8_t* begin, const uint8_t* end) {
	uint8_t entries[kMaxStoryEntries][kStoryEntry];
	if (const size_t n = StoryTeams(begin, end, entries, g_storyGuests))
		return g_storyBuild(map, entries[0], entries[0] + n * kStoryEntry);
	return g_storyBuild(map, begin, end);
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

void LogBoneCost() {
	const uint32_t queries = g_queries.exchange(0);
	const uint64_t ticks = g_queryTicks.exchange(0);
	if (!queries) return;
	LARGE_INTEGER frequency;
	QueryPerformanceFrequency(&frequency);
	Log("sidecar: guests: bones: %u queries, %llu us", queries,
	    static_cast<unsigned long long>(ticks * 1000000 / static_cast<uint64_t>(frequency.QuadPart)));
}

void ResetCaches() {
	AcquireSRWLockExclusive(&g_posesLock);
	g_poses.Clear();
	ReleaseSRWLockExclusive(&g_posesLock);
	AcquireSRWLockExclusive(&g_cacheLock);
	ClearBoneCaches(g_readable, g_pacManMotions, g_pacManSkeletons, g_otherAux);
	ReleaseSRWLockExclusive(&g_cacheLock);
}

void BattleReset() {
	LogBoneCost(); // the battle before, when its result did not log it
	ResetCaches();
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
	bool bones = true;
	if (mask >> kPCM & 1) {
		constexpr uint8_t pacMan = 1 << kPCM;
		BuildAliases(g_aliases);
		g_aliasesBack = Rebase(sites.textureAliases.va + sites.textureAliases.size);
		ok &= Install("textures", {HookWrite(sites.textureAliases, base, reinterpret_cast<const void*>(AliasStub))}, pacMan, base);
		// The resource cache's reuse (load time only): research §7 guesses Pac-Man's aliases and a second instance of
		// a guest's model need their own copies. SFXT_GUEST_CACHE=0 leaves it, for the A/B of step 4.
		if (const char* env = getenv("SFXT_GUEST_CACHE"); env && !atoi(env)) Log("sidecar: guests: cache off (SFXT_GUEST_CACHE=0)");
		else ok &= Install("cache", SiteWrites(sites.cache, sites.cacheCount, pacMan, base), pacMan, base);
		if (const char* env = getenv("SFXT_GUEST_BONES"); env && !atoi(env)) {
			bones = false;
			Log("sidecar: guests: bones off (SFXT_GUEST_BONES=0: the fingerprint says on-nobones)");
		} else {
			g_poseBlend = Rebase(sites.poseBlend);
			g_bonesBack = Rebase(sites.bonesMissingDone); // both exits: the branch's own jump, past the found copy
			// The blend call's target is the blend: checked with the call's bytes.
			ok &= Install("bones", {HookWrite(sites.bonesBlendCall, base, reinterpret_cast<const void*>(BlendStub), true),
			                        HookWrite(sites.bonesMissing, base, reinterpret_cast<const void*>(BoneStub))},
			              pacMan, base);
		}
	}
	if (const uint8_t two = mask & (1 << kMGM | 1 << kPCM)) {
		ok &= Install("story", SiteWrites(sites.story, sites.storyCount, two, base), two, base);
		g_storyBuild = reinterpret_cast<StoryBuildFn>(Rebase(sites.storyTeamsBuild));
		g_storyGuests = two;
		std::vector<Write> arcade{HookWrite(sites.storyTeamsCall, base, reinterpret_cast<const void*>(StoryTeamsHook), true)};
		const auto pointer = [](uintptr_t at, uintptr_t from, const char* to) {
			return PointerWrite(Rebase(at), static_cast<uint32_t>(Rebase(from)), static_cast<uint32_t>(reinterpret_cast<uintptr_t>(to)));
		};
		for (int i = 0; i < 2; ++i) {
			if (two >> kPCM & 1) arcade.push_back(pointer(sites.demoOverlay[i], sites.emptyString, kDemoOverlay[i]));
			if (two >> (i ? kPCM : kMGM) & 1) arcade.push_back(pointer(sites.vsMusic[i], sites.vsMusicDefault, kVsMusic[i]));
		}
		ok &= Install("arcade", std::move(arcade), two, base);
	}
	if (!ok) {
		// All or none: a peer with some of the features would build other fighters than one with all or none.
		Restore();
		return Log("sidecar: guests: off (a feature above did not go in: every guest feature is put back)");
	}
	g_state = bones ? State::On : State::OnNoBones;
	g_playable = mask;
}

void Restore() {
	PutBack(g_features);
}

void Withdraw(const char* why) {
	// DllMain's thread, before the game data fingerprint's thread starts: nothing reads the state meanwhile. The mementoables
	// Apply registered stay, as on Apply's own put-back: unused without the guests' fighters.
	if (Withdraw(g_features, g_state, g_playable)) Log("sidecar: guests: off (%s: every guest feature is put back)", why);
}

} // namespace sfxt::guests
