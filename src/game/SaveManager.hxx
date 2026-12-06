#pragma once

// The game's save data manager, the one object every save reader starts from (CustomizeData, GemUnits, VoiceOptions,
// VersusLaunch's option read). Its getter is one function (BattleAddresses' versus.saveDataManager, S 0x408940, C
// 0x4089B0); this module owns that resolution, so the readers do not each keep a copy of the address. The manager holds
// its parts as shared_ptrs at fixed offsets: the custom colours at +0x28, the gem customize data at +0x48, the option
// data at +0x68, the game options at +0x08. Game thread. Includes: the game's address table and the C++ library alone
// (the room host never sees the game layer).

#include "BattleAddresses.hxx"

#include <cstddef>
#include <cstdint>
#include <optional>

namespace sfxt::game {

// The getter's address for the exe at `image`; once, from InstallGameMenuHooks before the readers run.
void InstallSaveManager(const BattleAddresses& addresses, const void* image = MainImage());
// The manager the game has loaded; null before the save is loaded (or when the getter is not the expected code).
std::uint8_t* SaveManager();
// One of the manager's parts (the shared_ptr at `offset`): the pointer it holds; none when it is empty, cannot be read,
// or the manager is not there.
std::optional<std::uintptr_t> SavePart(std::size_t offset);

} // namespace sfxt::game
