#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include "Hitch.hxx"
#include "Instance.hxx"
#include "OnlineBattleLog.hxx"
#include "net/ProjectileFacing.hxx"
#include "net/RngSeeds.hxx"
#include "Sfxt.hxx"

namespace sfxt {
namespace {

using SlotFn = int(__thiscall*)(void* self, MementoId* id);
// IMementoable<GameMementoKey>: 0 size, 1 construct in buffer, 2 destroy,
// 3 record(memento, id), 4 restore(memento, id).
using SizeFn = int(__thiscall*)(void* self);
using ConstructFn = void(__thiscall*)(void* self, void* buffer);
using DestroyFn = void(__thiscall*)(void* self, void* memento);
using RecordFn = int(__thiscall*)(void* self, void* memento, MementoId* id);

void** Vftable(const void* object) {
	return *reinterpret_cast<void** const*>(object);
}

std::vector<std::pair<uintptr_t, size_t>>& AddedMementoables() {
	static std::vector<std::pair<uintptr_t, size_t>> added;
	return added;
}

const std::unordered_map<uintptr_t, size_t>& MementoableOffsets() {
	static const std::unordered_map<uintptr_t, size_t> offsets = [] {
		std::unordered_map<uintptr_t, size_t> m;
		for (size_t i = 0; i < g_build->mementoCount; ++i) m[Rebase(g_build->mementos[i].vftable)] = g_build->mementos[i].offset;
		for (const auto& [vftable, offset] : AddedMementoables()) m[vftable] = offset;
		return m;
	}();
	return offsets;
}

const MementoEntry kSteamMementos[] = {
#include "MementoTable.inc"
};
const MementoEntry kCommunityMementos[] = {
#include "MementoTable.Community.inc"
};

const Build kBuilds[] = {
	// Steam SFTK.exe (SteamStub 3.1) and the same file with SteamStub removed
	// (SFTK.dbg.exe a192450d..., unpacked 662b50cd...): one link, same addresses.
	{"Steam", 0x515E967B, 0x831140, 0x828520, 0x881870, 0x881120, 0x880410, 0x880320, 0x49B0C0, 0x9A8D00, 0x9CB900, 0x7F6440, 0x9A8A70, 0x4258B0, 0x9A9D00, 0x7A67F0, 0x8C2D90, 0x47E910, 0x832570, 0x832390, 0xBB9440, 0xBB7230, 0xBB9940, 0xBB8110, 0x9F6DC0, 0x446560, 0xB38758, 0xB38731, 0x1F0, 0x9ABDA0, 0xBD7500, 0x9A9330, 0x4252F0, 0x425380, 0x817A10, 0x817440, 0x8174D0, 0x450320, 0x9A7EE0, 0x624EFB, 0x425CA0, 0x426BD0, 0x9B9C50, 0x53D7A0, 0x537730, 0x8B8270, 0x533AD0, 0xAFC100, 0xAFC1E0, 0x423D70, 0x423C40, 0xFC5810, 0x9FC6A0, 0x9FC2E0, 0xE3F2C0, 0xE3512C, 0xE34F84, {0x1331994, 0x11D01F8},
	 kSteamMementos, std::size(kSteamMementos), 0x577510, 0x8029E0, 0x85BD00},
	// GFWL retail SFTK.exe as patched by the Fix v1.1 Community edition (fc1d9604...).
	{"Community Fix v1.1", 0x515E88D7, 0x82BF50, 0x823330, 0x87C6A0, 0x87BF50, 0x87B240, 0x87B150, 0x49B7D0, 0x9A4450, 0x9C7040, 0x7F1240, 0x9A41C0, 0x425540, 0x9A5450, 0x7A5F80, 0x8BDBA0, 0x481290, 0x82D380, 0x82D1A0, 0xBB4820, 0xBB2610, 0xBB4D20, 0xBB34F0, 0x9F2660, 0x4464B0, 0xB33C0C, 0xB33BEC, 0x1DC, 0x9A74F0, 0xBD2900, 0x9A4A80, 0x424F30, 0x424FD0, 0x812810, 0x812240, 0x8122D0, 0x450710, 0x9A3630, 0x6249FB, 0x425950, 0x426BE0, 0x9B5390, 0x456080, 0x53D5E0, 0x8B3090, 0x533CF0, 0xAF7A30, 0xAF7B10, 0x423990, 0x423860, 0xFBF610, 0x9F7F40, 0x9F7B80, 0xE3A290, 0xE300FC, 0xE2FF54, {0x132B76C, 0x11C9FF8},
	 kCommunityMementos, std::size(kCommunityMementos), 0x577000, 0x7FD7E0, 0x856B20},
};

} // namespace

const Build* g_build;

const Build* DetectBuild() {
	auto* image = reinterpret_cast<const BYTE*>(GetModuleHandleW(nullptr));
	auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(image + reinterpret_cast<const IMAGE_DOS_HEADER*>(image)->e_lfanew);
	// System::Update's prologue, the same in every build; a packed exe's code is encrypted.
	static const BYTE kPrologue[] = {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF8, 0x83, 0xEC, 0x1C};
	for (const Build& b : kBuilds) {
		if (b.linkTime == nt->FileHeader.TimeDateStamp && !memcmp(reinterpret_cast<void*>(Rebase(b.systemUpdate)), kPrologue, sizeof(kPrologue))) return &b;
	}
	return nullptr;
}

void AddMementoable(uintptr_t vftable, size_t offset) {
	AddedMementoables().emplace_back(vftable, offset);
}

const char* ClassName(const void* object) {
	const BYTE* col = reinterpret_cast<const BYTE*>(Vftable(object)[-1]);
	const BYTE* typeDescriptor = *reinterpret_cast<const BYTE* const*>(col + 12);
	return reinterpret_cast<const char*>(typeDescriptor + 8);
}

void System::RecordAll(DWORD id) {
	MementoId mementoId{id, 0};
	ForEachObject([&](void* object) { reinterpret_cast<SlotFn>(Vftable(object)[RecordSlot])(object, &mementoId); });
}

namespace {
// Battle::Sound::Detail::Actor, by its class name once and by its vftable after.
bool IsSoundActor(const void* object) {
	static uintptr_t soundActorVftable;
	const auto vftable = reinterpret_cast<uintptr_t>(Vftable(object));
	if (!soundActorVftable && strstr(ClassName(object), "?AVActor@Detail@Sound@Battle")) soundActorVftable = vftable;
	return vftable == soundActorVftable;
}
} // namespace

// Every object's restore but the sound Actor's. That one saves nothing (its record is a bare return) and its restore
// (C 0x87C100, S 0x8812D0, the same code; disassembled 2026-12-01) stops every busy player of categories 1, 2 and 5..12
// started after the frame in the id's second word (0 here: every one), for the game's own rollback, which plays them
// again in its replay. Here the sounds of a simulated frame are stubs (net/SoundStubs.hxx) and a replay starts no real
// sound, so that stop cut every real sound at each rollback and none came back (run 20261201-222723: 218 of 227 lost
// their player in the frame after a restore). The restore writes only the real players (cue, serial, age and their CRI
// player), which a simulated frame reads through a real handle alone: a sound started outside the frames. Its answer
// was this machine's before too (it changed at this machine's own rollbacks); SFXT_SOUND_LOG counts such calls.
// StressCheck (no stubs: a replay's plays are dropped) used to end the first pass's real sounds here as well; they now
// play on, and a replayed frame that asks about one hears what the first pass heard.
void System::RestoreAll(DWORD id) {
	MementoId mementoId{id, 0};
	bool soundActor = false;
	ForEachObject([&](void* object) {
		if (IsSoundActor(object)) soundActor = true;
		else reinterpret_cast<SlotFn>(Vftable(object)[RestoreSlot])(object, &mementoId);
	});
	if (static bool logged; !soundActor && !logged) {
		logged = true;
		Log("sound: a restore met no sound Actor (logged once): if one exists under another name, rollbacks cut its sounds");
	}
}

bool System::HasId(DWORD id) const {
	bool found = false;
	ForEachObject([&](void* object) {
		if (reinterpret_cast<uintptr_t>(Vftable(object)) != Rebase(g_build->timeDirectorVftable)) return;
		// GameMementoKey: {mementoable, metadata(12-byte {lo, hi, memento}), count, ...}
		const DWORD* key = reinterpret_cast<const DWORD*>(static_cast<BYTE*>(object) + kTimeDirectorKey);
		const DWORD* metadata = reinterpret_cast<const DWORD*>(key[1]);
		for (DWORD i = 0; metadata && i < key[2]; ++i) {
			found |= metadata[i * 3] == id && metadata[i * 3 + 1] == 0;
		}
	});
	return found;
}

namespace {

// Eva::EmRandom: 32-bit seed at +4 (next() does seed = seed*0x19660D + 0x3C6EF35F,
// rol 16). The seed is the whole state.

// Battle-global EmRandom seeds (at these +4 addresses). Read in ~20 places incl.
// the damage path, but also by process-wide code (input/dash timing, the HUD). The
// resim needs them at the rolled-back value, yet the live game must keep its own
// progression, so a check sets them for the resim and puts the live values back
// after (PeekGlobalRng/PokeGlobalRng), never rewinding them for good.
// BETA13: only the first, the EmRandom singleton's (C 0x132B768, drawn through 0x7D2540: the voice lines among
// others). The second is the global XG::Eva::EmEffect's own EmRandom (C 0x11C9FF4, made by 0x780580, the only code
// that names it), drawn only by EmEffect's effect spawn (vf 0x7806B0 at 0x780763: each new effect instance's seed,
// under its critical section, from the decor's DecorFx factory 0xB51720 among others) and from a thread outside the
// battle as well (lab run 20261119-0844: every other-thread write, all inside the swapped window). Swapped in, that
// thread's draws landed in the sim stream at a time no machine shares, so the stream could never match; nothing
// gameplay reads it, so it stays the process's own.

size_t MementoSize(void* object) {
	auto it = MementoableOffsets().find(reinterpret_cast<uintptr_t>(Vftable(object)));
	if (it == MementoableOffsets().end()) return 0;
	void* mementoable = static_cast<BYTE*>(object) + it->second;
	return reinterpret_cast<SizeFn>(Vftable(mementoable)[0])(mementoable);
}

// EmRandom seed offsets within an object type, found once by scanning (bounded by
// the memento size so the scan stays inside the object).
const std::vector<size_t>& RngOffsets(void* object) {
	static std::unordered_map<uintptr_t, std::vector<size_t>> byVftable;
	uintptr_t vftable = reinterpret_cast<uintptr_t>(Vftable(object));
	auto it = byVftable.find(vftable);
	if (it != byVftable.end()) return it->second;
	std::vector<size_t> offsets;
	size_t size = MementoSize(object);
	for (size_t o = 0; o + 8 <= size; o += 4) {
		if (*reinterpret_cast<uintptr_t*>(static_cast<BYTE*>(object) + o) == Rebase(g_build->emRandomVftable)) offsets.push_back(o + 4);
	}
	return byVftable.emplace(vftable, std::move(offsets)).first->second;
}

// Saved seeds, by frame id: the absolute address of each seed and its value; pruned to a short window. An address
// is not stable for a battle (a projectile goes, its block is reused): net/RngSeeds.hxx.
std::unordered_map<DWORD, std::vector<net::SavedSeed>> g_rngRing;
// The battle-global seeds by frame id (parallel to g_rngRing).

} // namespace

void System::SnapshotRng(DWORD id) {
	auto& saved = g_rngRing[id];
	saved.clear();
	const auto emRandom = static_cast<std::uint32_t>(Rebase(g_build->emRandomVftable));
	ForEachObject([&](void* object) {
		for (size_t off : RngOffsets(object)) {
			auto* seed = reinterpret_cast<std::uint32_t*>(static_cast<BYTE*>(object) + off);
			if (net::IsSeed(seed, emRandom)) saved.push_back({seed, *seed}); // net/RngSeeds.hxx: this instance's word
		}
	});
	for (auto it = g_rngRing.begin(); it != g_rngRing.end();) {
		if (id - it->first > 120 && id >= it->first) it = g_rngRing.erase(it);
		else it = std::next(it);
	}
}

void System::RestoreRng(DWORD id) const {
	auto it = g_rngRing.find(id);
	if (it == g_rngRing.end()) return;
	// Only where an EmRandom still is: its object may have gone since the save and its memory been reused.
	net::RestoreSeeds(it->second, static_cast<std::uint32_t>(Rebase(g_build->emRandomVftable)));
}

DWORD System::PeekGlobalRng() const { return *reinterpret_cast<DWORD*>(Rebase(g_build->globalRngSeeds[0])); }

void System::PokeGlobalRng(DWORD seed) const { *reinterpret_cast<DWORD*>(Rebase(g_build->globalRngSeeds[0])) = seed; }

DWORD System::RingValidCount() const {
	DWORD count = 0;
	ForEachObject([&](void* object) {
		if (reinterpret_cast<uintptr_t>(Vftable(object)) != Rebase(g_build->timeDirectorVftable)) return;
		const DWORD* key = reinterpret_cast<const DWORD*>(static_cast<BYTE*>(object) + kTimeDirectorKey);
		const DWORD* metadata = reinterpret_cast<const DWORD*>(key[1]);
		for (DWORD i = 0; metadata && i < key[2]; ++i) {
			if (metadata[i * 3] != 0xFFFFFFFF && metadata[i * 3 + 1] == 0) ++count;
		}
	});
	return count;
}

std::vector<System::ObjectState> System::SaveStates() const {
	static std::vector<BYTE> scratch, twin;
	MementoId probe{0xFFFFFFFE, 0xFFFFFFFE};
	std::vector<ObjectState> states;
	ForEachObject([&](void* object) {
		auto it = MementoableOffsets().find(reinterpret_cast<uintptr_t>(Vftable(object)));
		if (it == MementoableOffsets().end()) return;
		void* mementoable = static_cast<BYTE*>(object) + it->second;
		void** vt = Vftable(mementoable);
		size_t size = reinterpret_cast<SizeFn>(vt[0])(mementoable);
		scratch.assign(size, 0);
		twin.assign(size, 0);
		for (BYTE* m : {scratch.data(), twin.data()}) {
			reinterpret_cast<ConstructFn>(vt[1])(mementoable, m);
			reinterpret_cast<RecordFn>(vt[3])(mementoable, m, &probe);
		}
		// Skip the memento's own vftable. The copy is masked, not the mementos:
		// their destructors still need those pointers.
		std::vector<BYTE> bytes(scratch.begin() + (size > 4 ? 4 : size), scratch.end());
		for (size_t o = 4; o + 4 <= size; o += 4) {
			if (memcmp(&scratch[o], &twin[o], 4)) memset(&bytes[o - 4], 0, 4);
		}
		states.push_back({object, std::move(bytes)});
		reinterpret_cast<DestroyFn>(vt[2])(mementoable, scratch.data());
		reinterpret_cast<DestroyFn>(vt[2])(mementoable, twin.data());
	});
	return states;
}

std::vector<System::ObjectState> System::GameplayStates() const {
	// Render state that a resim does not reproduce and gameplay does not read: the
	// fighters' animation pose and bone matrices (memento +0x12C..+0x1A2C; it also
	// differs by 1 ULP between Windows and Proton), the camera and the Vfx containers.
	// Proven on a PC/Deck delay-0 match: with these skipped, every other byte of every
	// object stayed identical for 12000 frames across 21+ rollbacks. The rest of the
	// fighter, including its input history (+0x22xx..+0x25xx), is hashed.
	// ponytail: proven on one match of scripted inputs; if a desync shows only after hits,
	// suspect boxes derived from the pose.
	constexpr size_t kPoseBegin = 0x12C, kPoseEnd = 0x1A2C;
	// Words that differ between two PCs from the first battle frame on and never
	// converge: heap pointers, pointers into the (ASLR-based) exe image and fields the
	// game leaves uninitialised. Hashing them would make the checksums of two peers
	// differ always (PC vs Deck state diff, identical apart from these from frame 0).
	// ponytail: taken from one PC/Deck match; add offsets if a frame-0 diff shows more.
	static const struct { const char* cls; std::vector<size_t> offsets; } kPerMachine[] = {
		{"Team@Battle", {0xC}},
		{"Chara@Battle@SFTK@XG@@", {0x128, 0x1B00, 0x1B20, 0x1B40, 0x1BD4, 0x1BDC, 0x1BE0, 0x1C0C, 0x1C84, 0x1C88, 0x1C8C, 0x1E98, 0x1FF0,
		                            0x203C, 0x2040, 0x2044, 0x207C, 0x2080, 0x20CC, 0x20D0, 0x211C, 0x2120, 0x216C, 0x2170,
		                            0x21BC, 0x21CC, 0x257C, 0x2580, 0x25AC, 0x260C, 0x263C, 0x28CC}},
		{"Actor@Detail@Projectile", {0xBC, 0xC0, 0xEC, 0x164, 0x168, 0x16C, 0x204, 0x378, 0x4D0, 0x51C, 0x520, 0x56C}},
		{"PostEffectActor@Vfx", {0xC}},
	};
	auto states = SaveStates();
	for (auto& s : states) {
		const char* name = ClassName(s.object);
		if (strstr(name, "AI@Battle") || strstr(name, "Training@Battle") || strstr(name, "Manager@Detail@Projectile") ||
		    strstr(name, "Director@View") || strstr(name, "Container@Impl@Vfx")) {
			s.bytes.clear();
			continue;
		}
		bool fighter = reinterpret_cast<uintptr_t>(Vftable(s.object)) == Rebase(g_build->charaActorVftable);
		const std::vector<size_t>* skip = nullptr;
		for (const auto& p : kPerMachine) if (strstr(name, p.cls) && !strstr(name, "Coordinator")) skip = &p.offsets;
		// A projectile facing the camera: its matrix rows are the camera's render product (net/ProjectileFacing.hxx).
		if (strstr(name, "Actor@Detail@Projectile"))
			net::SkipCameraRows(s.bytes.data(), s.bytes.size(), static_cast<const BYTE*>(s.object)[net::kProjectileFacing]);
		for (size_t o = 0; o < s.bytes.size(); ++o) {
			if ((fighter && o >= kPoseBegin && o < kPoseEnd) || (skip && std::find(skip->begin(), skip->end(), o & ~size_t{3}) != skip->end())) {
				s.bytes[o] = 0;
			}
		}
	}
	return states;
}

uint32_t System::Checksum(const std::vector<ObjectState>& states) {
	uint32_t h = 2166136261u;
	for (const auto& s : states)
		for (BYTE b : s.bytes) h = (h ^ b) * 16777619u;
	return h;
}

uint32_t System::GameplayChecksum() const { return Checksum(GameplayStates()); }

bool FighterComponentRange(const void* fighter, int k, size_t& begin, size_t& end) {
	if (!g_build || k < 0 || k >= kFighterComponents) return false;
	const auto vftable = reinterpret_cast<uintptr_t>(Vftable(fighter));
	if (vftable != Rebase(g_build->charaActorVftable)) return false;
	auto it = MementoableOffsets().find(vftable);
	if (it == MementoableOffsets().end()) return false;
	void* mementoable = const_cast<BYTE*>(static_cast<const BYTE*>(fighter)) + it->second;
	void** vt = Vftable(mementoable);
	const size_t size = static_cast<size_t>(reinterpret_cast<SizeFn>(vt[0])(mementoable));
	if (size < kFighterComponentTable + 4 * kFighterComponents) return false;
	// The table comes from the construct alone: no record needed.
	std::vector<BYTE> buffer(size, 0);
	reinterpret_cast<ConstructFn>(vt[1])(mementoable, buffer.data());
	std::array<uint32_t, kFighterComponents> table{};
	memcpy(table.data(), &buffer[kFighterComponentTable], sizeof table);
	reinterpret_cast<DestroyFn>(vt[2])(mementoable, buffer.data());
	uint32_t b = 0, e = 0;
	if (!online::ComponentSpan(table.data(), kFighterComponents, k, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(buffer.data())),
	                           static_cast<uint32_t>(size), b, e) ||
	    b < 4)
		return false;
	begin = b - 4; // the hashed bytes leave out the memento's vftable
	end = e - 4;
	return true;
}

void WriteStateDump(const wchar_t* name, const std::vector<System::ObjectState>& states) {
	const hitch::Timer timer(net::FramePart::Dump);
	std::wstring path = instance::DataPath(name);
	if (path.empty()) return;
	// The text here, while the objects (their class names) are alive; the file on the log's thread (HITCH).
	static const char digits[] = "0123456789abcdef";
	std::string text;
	for (const auto& s : states) {
		text += ClassName(s.object);
		text += ' ';
		for (BYTE b : s.bytes) text += digits[b >> 4], text += digits[b & 15];
		text += '\n';
	}
	PostLogJob([path = std::move(path), text = std::move(text)] {
		if (FILE* f = _wfopen(path.c_str(), L"w")) { // text mode: CRLF on disk, as before
			fwrite(text.data(), 1, text.size(), f);
			fclose(f);
		}
	});
}

} // namespace sfxt
