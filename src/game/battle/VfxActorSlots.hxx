#pragma once

// The vftable slots of a Vfx object (XG::SFTK::Battle::Vfx::Impl::Actor) the rollback core calls, in one place. Both
// builds share them (IDA: Steam vf11..vf15 at 0x87E7C0 and 0x49BE10..0x49BE40, Community 0x49C620..0x49C650):
//
//   slot 11  the kill (an int: 0 from the reclaim, 1 from the restore): the actor reset, its effect released
//   slot 12  set the spawn id: the container's spawn (slot 11) stamps the clock with it
//   slot 13  the spawn id: what the container's restore (slot 7) compares with the restored key's high word
//   slot 15  alive (BattleEffects hooks it; call the original through the hook)
//
// The spawn id and the alive word live in the container's arena (the object's +0x58 and +0x5C point into its slice), so
// the memento's arena copy writes them back. Game code; Windows x86 only.

#include <cstdint>

namespace sfxt::game::vfx_actor {

inline void** Vtable(void* object) { return *static_cast<void***>(object); }

inline std::int32_t SpawnId(void* object) {
	using Get = std::int32_t(__thiscall*)(void*);
	return reinterpret_cast<Get>(Vtable(object)[13])(object);
}

inline void SetSpawnId(void* object, std::int32_t id) {
	using Set = void(__thiscall*)(void*, std::int32_t);
	reinterpret_cast<Set>(Vtable(object)[12])(object, id);
}

// As the reclaim kills (slot 11 with 0).
inline void Kill(void* object) {
	using KillFn = void(__thiscall*)(void*, int how);
	reinterpret_cast<KillFn>(Vtable(object)[11])(object, 0);
}

} // namespace sfxt::game::vfx_actor
