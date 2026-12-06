// The player's per-character voice in the game's loaded save (VoiceOptions.hxx).
#include "VoiceOptions.hxx"

#include "MemoryReader.hxx"
#include "SaveManager.hxx"

namespace sfxt::game {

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

std::optional<Voice> SavedVoice(int fighter) {
	const std::optional<std::uintptr_t> option = SavePart(voiceoptions::kManagerOptions);
	if (!option) return std::nullopt;
	return ReadVoice(ProcessMemory(), *option, fighter);
}

} // namespace sfxt::game
