// The player's custom colours in the game's loaded save (CustomizeData.hxx).
#include "CustomizeData.hxx"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstring>

#include "GameLog.hxx"

namespace sfxt::game {

const char* Describe(SaveReadError error) {
	switch (error) {
	case SaveReadError::Unreadable: return "the save data could not be read";
	case SaveReadError::NoFighter: return "the save has no record of that fighter";
	case SaveReadError::BadValue: return "the record holds an id the save cannot hold";
	}
	return "?";
}

namespace {

using namespace customize;
using msvc::ReadShortString;
using msvc::kNodeLeft;
using msvc::kNodeParent;
using msvc::kNodeRight;

} // namespace

SaveRead ReadFighterPalettes(const MemoryReader& memory, std::uintptr_t data, std::string_view code) {
	SaveRead result;
	if (!data) return result;
	const auto head = memory.Get<std::uint32_t>(data + kMapHead);
	if (!head || !*head) return result;
	auto node = memory.Get<std::uint32_t>(*head + kNodeParent); // the root
	for (int depth = 0; node && depth < kMaxDepth; ++depth) {
		const auto nil = memory.Get<std::uint8_t>(*node + kNodeIsNil);
		if (!nil) return result;
		if (*nil) {
			result.error = SaveReadError::NoFighter;
			return result;
		}
		const std::optional<std::string> key = ReadShortString(memory, *node + kNodeKey);
		if (!key) return result;
		if (code == *key) {
			std::int32_t raw[kSaveCostumes][kSaveSlots][kPaletteClusters];
			static_assert(sizeof raw == kRecordBytes);
			if (!memory.Read(*node + kNodeRecord, raw, sizeof raw)) return result;
			FighterPalettes palettes{};
			for (int costume = 0; costume < kSaveCostumes; ++costume)
				for (int slot = 0; slot < kSaveSlots; ++slot)
					for (std::size_t cluster = 0; cluster < kPaletteClusters; ++cluster) {
						const std::int32_t id = raw[costume][slot][cluster];
						if (id < 0 || id > kMaxPaletteId) {
							result.error = SaveReadError::BadValue;
							return result;
						}
						palettes[costume][slot][cluster] = static_cast<std::uint8_t>(id);
					}
			result.palettes = palettes;
			return result;
		}
		node = memory.Get<std::uint32_t>(*node + (code < *key ? kNodeLeft : kNodeRight));
	}
	return result;
}

std::array<PaletteColour, kPaletteEntries> PaletteFromFloats(const float (&rgba)[kPaletteEntries][4]) {
	std::array<PaletteColour, kPaletteEntries> palette{};
	const auto byte = [](float v) { return static_cast<std::uint8_t>(v <= 0.f ? 0 : v >= 1.f ? 255 : static_cast<int>(v * 255.f + 0.5f)); };
	for (std::size_t i = 0; i < kPaletteEntries; ++i) {
		const float* c = rgba[i];
		palette[i] = {byte(c[0]), byte(c[1]), byte(c[2]), c[0] == 0.f && c[1] == 0.f && c[2] == 0.f && c[3] == 0.f};
	}
	return palette;
}

namespace {

using SaveManagerFn = std::uint8_t*(__cdecl*)();
using CommitFn = std::uintptr_t(__stdcall*)(std::uint8_t* context);

constexpr std::size_t kManagerCustomizeData = 0x28; // the save data manager's CharaCustomizeData (a shared_ptr's pointer)
constexpr std::size_t kContextCode = 0x08;          // the editor context's fighter code (std::string)
// The save data manager's CharaCustomizeFlag and its "first-visit help shown" byte (the mode's select shows the help pages
// while it is 0, then sets it and marks the save dirty).
constexpr std::size_t kManagerCustomizeFlag = 0x88, kFlagHelpSeen = 0x34;

struct State {
	SaveManagerFn saveManager = nullptr;
	void* commit = nullptr;
	const float (*palette)[kPaletteEntries][4] = nullptr;
	std::atomic<std::uint32_t> commits{0};
};
State s_state;

std::uintptr_t __stdcall CommitDetour(std::uint8_t* context) {
	const std::optional<std::string> code = msvc::ReadShortString(ProcessMemory(), reinterpret_cast<std::uintptr_t>(context) + kContextCode);
	const SaveRead before = code ? SavedPalettes(*code) : SaveRead{};
	const std::uintptr_t result = reinterpret_cast<CommitFn>(s_state.commit)(context);
	const SaveRead after = code ? SavedPalettes(*code) : SaveRead{};
	if (code && after.palettes && (!before.palettes || *before.palettes != *after.palettes)) {
		++s_state.commits;
		for (int costume = 0; costume < kSaveCostumes; ++costume)
			for (int slot = 0; slot < kSaveSlots; ++slot) {
				const Palette& ids = (*after.palettes)[costume][slot];
				if (before.palettes && (*before.palettes)[costume][slot] == ids) continue;
				GameLog("costumes: the editor saved %s costume %d custom %d: %d.%d.%d.%d.%d.%d.%d.%d.%d.%d", code->c_str(), costume + 1,
					slot + 1, ids[0], ids[1], ids[2], ids[3], ids[4], ids[5], ids[6], ids[7], ids[8], ids[9]);
			}
	} else {
		GameLog("costumes: the editor left %s with no change", code ? code->c_str() : "?");
	}
	return result;
}

} // namespace

void InstallCustomizeData(HookSet& hooks, const BattleAddresses& a, const void* image) {
	s_state.saveManager = reinterpret_cast<SaveManagerFn>(Resolve(a.versus.saveDataManager.va, image));
	s_state.palette = reinterpret_cast<const float (*)[kPaletteEntries][4]>(Resolve(a.costume.paletteRgba.va, image));
	s_state.commit = Resolve(a.costume.commit.va, image);
	hooks.Attach(&s_state.commit, reinterpret_cast<void*>(&CommitDetour), "costume.commit", a.costume.commit.prologue);
}

std::uintptr_t CustomizeDataAddress() {
	if (!s_state.saveManager) return 0;
	const std::uint8_t* manager = s_state.saveManager();
	if (!manager) return 0;
	return ProcessMemory().Get<std::uint32_t>(reinterpret_cast<std::uintptr_t>(manager) + kManagerCustomizeData).value_or(0);
}

SaveRead SavedPalettes(std::string_view code) {
	return ReadFighterPalettes(ProcessMemory(), CustomizeDataAddress(), code);
}

std::uint32_t CommitsSeen() {
	return s_state.commits;
}

void MarkHelpSeen() {
	if (!s_state.saveManager) return;
	std::uint8_t* manager = s_state.saveManager();
	auto* flags = manager ? *reinterpret_cast<std::uint8_t**>(manager + kManagerCustomizeFlag) : nullptr;
	if (flags) flags[kFlagHelpSeen] = 1;
}

std::optional<std::array<PaletteColour, kPaletteEntries>> GamePalette() {
	if (!s_state.palette) return std::nullopt;
	const std::array<PaletteColour, kPaletteEntries> palette = PaletteFromFloats(*s_state.palette);
	const bool built = std::any_of(palette.begin(), palette.end(), [](const PaletteColour& c) { return !c.blank; });
	if (!built) return std::nullopt;
	return palette;
}

} // namespace sfxt::game
