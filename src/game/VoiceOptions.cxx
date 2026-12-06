// The player's per-character voice in the game's loaded save (VoiceOptions.hxx).
#include "VoiceOptions.hxx"

#include "CodePatch.hxx"

namespace sfxt::game {

namespace {

using SaveManagerFn = std::uint8_t*(__cdecl*)();

SaveManagerFn s_saveManager = nullptr;

} // namespace

std::optional<Voice> ReadVoice(const MemoryReader& memory, std::uintptr_t optionData, int fighter) {
	if (!optionData || fighter < 0) return std::nullopt;
	const auto begin = memory.Get<std::uint32_t>(optionData + voiceoptions::kVoicesBegin);
	const auto end = memory.Get<std::uint32_t>(optionData + voiceoptions::kVoicesEnd);
	if (!begin || !end || *end < *begin) return std::nullopt;
	if (static_cast<std::size_t>(fighter) >= (*end - *begin) / sizeof(std::uint32_t)) return std::nullopt;
	const auto value = memory.Get<std::uint32_t>(*begin + static_cast<std::uint32_t>(fighter) * sizeof(std::uint32_t));
	if (!value || *value > static_cast<std::uint32_t>(Voice::English)) return std::nullopt;
	return static_cast<Voice>(*value);
}

void InstallVoiceOptions(const BattleAddresses& addresses, const void* image) {
	s_saveManager = reinterpret_cast<SaveManagerFn>(Resolve(addresses.versus.saveDataManager.va, image));
}

std::optional<Voice> SavedVoice(int fighter) {
	if (!s_saveManager) return std::nullopt;
	const std::uint8_t* manager = s_saveManager();
	if (!manager) return std::nullopt;
	const auto option = ProcessMemory().Get<std::uint32_t>(reinterpret_cast<std::uintptr_t>(manager) + voiceoptions::kManagerOptions);
	if (!option || !*option) return std::nullopt;
	return ReadVoice(ProcessMemory(), *option, fighter);
}

} // namespace sfxt::game
