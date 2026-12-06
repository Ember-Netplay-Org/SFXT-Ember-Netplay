// The game's save data manager (SaveManager.hxx).
#include "SaveManager.hxx"

#include "CodePatch.hxx"
#include "GameLog.hxx"
#include "MemoryReader.hxx"

namespace sfxt::game {

namespace {

using SaveManagerFn = std::uint8_t*(__cdecl*)();

SaveManagerFn s_getter = nullptr;

} // namespace

void InstallSaveManager(const BattleAddresses& addresses, const void* image) {
	const Code& getter = addresses.versus.saveDataManager;
	std::uint8_t* resolved = Resolve(getter.va, image);
	if (!getter.Present() || !PatternMatchesAt(getter.prologue, resolved)) {
		GameLog("save: the save data manager is not in place (%08zx): no save reads", static_cast<std::size_t>(getter.va));
		s_getter = nullptr;
		return;
	}
	s_getter = reinterpret_cast<SaveManagerFn>(resolved);
}

std::uint8_t* SaveManager() {
	return s_getter ? s_getter() : nullptr;
}

std::optional<std::uintptr_t> SavePart(std::size_t offset) {
	const std::uint8_t* manager = SaveManager();
	if (!manager) return std::nullopt;
	const auto part = ProcessMemory().Get<std::uint32_t>(reinterpret_cast<std::uintptr_t>(manager) + offset);
	if (!part || !*part) return std::nullopt;
	return *part;
}

} // namespace sfxt::game
