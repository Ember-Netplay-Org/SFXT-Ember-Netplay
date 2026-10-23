#include <array>
#include <cstring>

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

const std::unordered_map<uintptr_t, size_t>& MementoableOffsets() {
	static const std::unordered_map<uintptr_t, size_t> offsets = [] {
		std::unordered_map<uintptr_t, size_t> m;
		for (size_t i = 0; i < g_build->mementoCount; ++i) m[Rebase(g_build->mementos[i].vftable)] = g_build->mementos[i].offset;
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
	{"Steam", 0x515E967B, 0x831140, 0x828520, 0xBAA720, 0x9A8D00, 0x9CB900, 0x7F6440, 0x9A8A70, 0x4258B0, 0x9A9D00, 0x7A67F0, 0xE3F2C0, 0xE3512C, 0xE34F84, {0x1331994, 0x11D01F8},
	 kSteamMementos, std::size(kSteamMementos)},
	// GFWL retail SFTK.exe as patched by the Fix v1.1 Community edition (fc1d9604...).
	{"Community Fix v1.1", 0x515E88D7, 0x82BF50, 0x823330, 0xBA5B00, 0x9A4450, 0x9C7040, 0x7F1240, 0x9A41C0, 0x425540, 0x9A5450, 0x7A5F80, 0xE3A290, 0xE300FC, 0xE2FF54, {0x132B76C, 0x11C9FF8},
	 kCommunityMementos, std::size(kCommunityMementos)},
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

const char* ClassName(const void* object) {
	const BYTE* col = reinterpret_cast<const BYTE*>(Vftable(object)[-1]);
	const BYTE* typeDescriptor = *reinterpret_cast<const BYTE* const*>(col + 12);
	return reinterpret_cast<const char*>(typeDescriptor + 8);
}

void System::CallAll(MementoSlot slot, DWORD id) {
	MementoId mementoId{id, 0};
	ForEachObject([&](void* object) {
		reinterpret_cast<SlotFn>(Vftable(object)[slot])(object, &mementoId);
	});
}

void System::RecordAll(DWORD id) {
	CallAll(RecordSlot, id);
}

void System::RestoreAll(DWORD id) {
	CallAll(RestoreSlot, id);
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
constexpr size_t kGlobalRngCount = sizeof(Build::globalRngSeeds) / sizeof(uintptr_t);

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

// Saved seeds, by frame id: the absolute address of each seed and its value.
// Addresses are stable for a battle; pruned to a short window.
std::unordered_map<DWORD, std::vector<std::pair<DWORD*, DWORD>>> g_rngRing;
// The battle-global seeds by frame id (parallel to g_rngRing).
std::unordered_map<DWORD, std::array<DWORD, kGlobalRngCount>> g_globalRngRing;

} // namespace

void System::SnapshotRng(DWORD id) {
	auto& saved = g_rngRing[id];
	saved.clear();
	ForEachObject([&](void* object) {
		for (size_t off : RngOffsets(object)) {
			DWORD* seed = reinterpret_cast<DWORD*>(static_cast<BYTE*>(object) + off);
			saved.push_back({seed, *seed});
		}
	});
	auto& globals = g_globalRngRing[id];
	for (size_t i = 0; i < kGlobalRngCount; ++i) globals[i] = *reinterpret_cast<DWORD*>(Rebase(g_build->globalRngSeeds[i]));
	for (auto it = g_rngRing.begin(); it != g_rngRing.end();) {
		if (id - it->first > 120 && id >= it->first) { g_globalRngRing.erase(it->first); it = g_rngRing.erase(it); }
		else it = std::next(it);
	}
}

void System::RestoreRng(DWORD id) const {
	auto it = g_rngRing.find(id);
	if (it == g_rngRing.end()) return;
	for (auto& [seed, value] : it->second) *seed = value;
}

std::array<DWORD, 2> System::PeekGlobalRng() const {
	std::array<DWORD, 2> seeds{};
	for (size_t i = 0; i < kGlobalRngCount; ++i) seeds[i] = *reinterpret_cast<DWORD*>(Rebase(g_build->globalRngSeeds[i]));
	return seeds;
}

void System::PokeGlobalRng(const std::array<DWORD, 2>& seeds) const {
	for (size_t i = 0; i < kGlobalRngCount; ++i) *reinterpret_cast<DWORD*>(Rebase(g_build->globalRngSeeds[i])) = seeds[i];
}

void System::RestoreGlobalRng(DWORD id) const {
	auto it = g_globalRngRing.find(id);
	if (it != g_globalRngRing.end()) PokeGlobalRng(it->second);
}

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

uint32_t System::GameplayChecksum() const {
	// State that a rollback does not reproduce byte-for-byte but that both peers
	// converge on (proven: identical across two resims, only the one-shot forward
	// value differs), so it is netplay-safe and the game's own online mode skips it
	// too: the fighters' bone matrices and the VisualComponent-derived box transforms,
	// plus AI actors and the training director.
	constexpr size_t kBonesBegin = 0x102C, kBonesEnd = 0x1A2C;
	constexpr size_t kBoxesBegin = 0x2100, kBoxesEnd = 0x2700;
	uint32_t h = 2166136261u;
	auto fold = [&](BYTE b) { h = (h ^ b) * 16777619u; };
	for (const auto& s : SaveStates()) {
		const char* name = ClassName(s.object);
		if (strstr(name, "AI@Battle") || strstr(name, "Training@Battle")) continue;
		bool fighter = reinterpret_cast<uintptr_t>(Vftable(s.object)) == Rebase(g_build->charaActorVftable);
		for (size_t o = 0; o < s.bytes.size(); ++o) {
			if (fighter && ((o >= kBonesBegin && o < kBonesEnd) || (o >= kBoxesBegin && o < kBoxesEnd))) continue;
			fold(s.bytes[o]);
		}
	}
	return h;
}

} // namespace sfxt
