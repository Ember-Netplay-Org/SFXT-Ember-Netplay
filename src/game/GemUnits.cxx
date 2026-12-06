// The player's gem units in the game's loaded save (GemUnits.hxx).
#include "GemUnits.hxx"

#include <cstring>
#include <map>
#include <string>

#include "CodePatch.hxx"
#include "GameLog.hxx"
#include "GameString.hxx"

namespace sfxt::game {

const char* Describe(GemReadError error) {
	switch (error) {
	case GemReadError::Unreadable: return "the save's gem units could not be read";
	case GemReadError::NoFighter: return "the save has no gem units for that fighter";
	case GemReadError::BadValue: return "a gem unit holds an id the save cannot hold";
	}
	return "?";
}

GemUnitsRead ReadGemUnits(const MemoryReader& memory, std::uintptr_t data, int fighter) {
	using namespace gemunits;
	GemUnitsRead result;
	if (!data || fighter < 0) return result;
	const auto begin = memory.Get<std::uint32_t>(data + kRecordsBegin);
	const auto end = memory.Get<std::uint32_t>(data + kRecordsEnd);
	if (!begin || !end || *end < *begin) return result;
	if (static_cast<std::size_t>(fighter) >= (*end - *begin) / kRecordEntry) {
		result.error = GemReadError::NoFighter;
		return result;
	}
	const auto record = memory.Get<std::uint32_t>(*begin + static_cast<std::uint32_t>(fighter) * kRecordEntry);
	if (!record) return result;
	if (!*record) {
		result.error = GemReadError::NoFighter;
		return result;
	}
	std::uint8_t raw[kRecordBytes];
	if (!memory.Read(*record, raw, sizeof raw)) return result;
	SavedGemUnits units{};
	for (std::size_t u = 0; u < kSavedGemUnits; ++u) {
		const std::uint8_t* unit = raw + u * kUnitBytes;
		for (std::size_t slot = 0; slot < units[u].gems.size(); ++slot) {
			std::int32_t id = 0;
			std::memcpy(&id, unit + slot * kSlotBytes + kSlotGem, sizeof id);
			if (id < -1 || id >= 0xFFFF) {
				result.error = GemReadError::BadValue;
				return result;
			}
			units[u].gems[slot] = id == -1 ? kNoGems[slot] : static_cast<std::uint16_t>(id);
		}
		for (std::size_t c = 0; c < kNameChars; ++c) {
			char16_t ch = 0;
			std::memcpy(&ch, unit + kUnitName + c * sizeof ch, sizeof ch);
			if (!ch) break;
			units[u].name.push_back(ch);
		}
	}
	result.units = units;
	return result;
}

namespace {

using SaveManagerFn = std::uint8_t*(__cdecl*)();
using FighterPlaceFn = int(__cdecl*)(const GameString* code);

struct State {
	SaveManagerFn saveManager = nullptr;
	FighterPlaceFn fighterPlace = nullptr;
	std::map<std::string, int, std::less<>> places; // the game's order is fixed once it has booted
};
State s_state;

std::uintptr_t GemDataAddress() {
	if (!s_state.saveManager) return 0;
	const std::uint8_t* manager = s_state.saveManager();
	if (!manager) return 0;
	return ProcessMemory().Get<std::uint32_t>(reinterpret_cast<std::uintptr_t>(manager) + gemunits::kManagerGemData).value_or(0);
}

std::optional<int> PlaceOf(std::string_view code) {
	if (!s_state.fighterPlace) return std::nullopt;
	if (const auto known = s_state.places.find(code); known != s_state.places.end()) return known->second;
	const GameString name(code);
	const int place = s_state.fighterPlace(&name);
	s_state.places.emplace(std::string(code), place);
	return place;
}

} // namespace

bool InstallGemUnits(const BattleAddresses& a, const void* image) {
	const Code& place = a.gems.fighterPlace;
	if (!place.Present() || !PatternMatchesAt(place.prologue, Resolve(place.va, image))) {
		GameLog("gems: the game's fighter place is not in place (%08zx): no saved gem units", static_cast<std::size_t>(place.va));
		return false;
	}
	s_state.saveManager = reinterpret_cast<SaveManagerFn>(Resolve(a.versus.saveDataManager.va, image));
	s_state.fighterPlace = reinterpret_cast<FighterPlaceFn>(Resolve(place.va, image));
	return true;
}

GemUnitsRead SavedGemUnitsOf(std::string_view code) {
	const std::optional<int> place = PlaceOf(code);
	if (!place) return {};
	return ReadGemUnits(ProcessMemory(), GemDataAddress(), *place);
}

} // namespace sfxt::game
