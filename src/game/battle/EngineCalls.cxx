#include "game/battle/EngineCalls.hxx"

namespace sfxt::game {
namespace {

// Getters that write a shared_ptr {object, control block} to `out`; the object is what we keep.
using ComponentGetter = void*(__stdcall*)(void** out, void* fighter);
using VoiceGetter = void*(__stdcall*)(void** out, void** fighter);
using OwnerSlot13 = void(__thiscall*)(void* owner, void** out);
using EnterFn = void(__thiscall*)(std::uint8_t* machine);
constexpr std::size_t kTimeOwner = 0x4C, kTimeStateSlot = 13;

} // namespace

GameEngineCalls::GameEngineCalls(const BattleAddresses& addresses, const void* image)
	: addresses_(&addresses), image_(image) {}

std::uint8_t* GameEngineCalls::ActionComponent(void* fighter) {
	void* component[2] = {};
	reinterpret_cast<ComponentGetter>(Resolve(addresses_->components.actionComponent.va, image_))(component, fighter);
	return static_cast<std::uint8_t*>(component[0]);
}

std::uint8_t* GameEngineCalls::VoiceComponent(void* fighter) {
	const Code& getter = addresses_->components.voiceComponent;
	if (!getter.Present()) return nullptr;
	void* component[2] = {};
	void* shared[2] = {fighter, nullptr}; // the getter reads only the object of the shared_ptr it is given
	reinterpret_cast<VoiceGetter>(Resolve(getter.va, image_))(component, shared);
	return static_cast<std::uint8_t*>(component[0]);
}

std::uint8_t* GameEngineCalls::TimeState(void* timeDirector) {
	void* owner = *reinterpret_cast<void**>(static_cast<std::uint8_t*>(timeDirector) + kTimeOwner);
	void* out[2] = {};
	reinterpret_cast<OwnerSlot13>((*static_cast<void***>(owner))[kTimeStateSlot])(owner, out);
	return static_cast<std::uint8_t*>(out[0]);
}

const std::uint8_t* GameEngineCalls::ReplayRecorder() {
	const auto* io = *reinterpret_cast<const std::uint8_t* const*>(Resolve(addresses_->replay.io.va, image_));
	const auto vtable = reinterpret_cast<std::uintptr_t>(Resolve(addresses_->replay.ioVtable.va, image_));
	return io && *reinterpret_cast<const std::uintptr_t*>(io) == vtable ? io : nullptr;
}

void GameEngineCalls::ExitScene(std::uint8_t* machine) {
	const auto exitScene = reinterpret_cast<std::uintptr_t>(Resolve(addresses_->flow.sceneExit.va, image_));
	__asm {
		push esi
		mov esi, machine
		call exitScene
		pop esi
	}
}

void GameEngineCalls::EnterScene(std::uint8_t* machine) {
	reinterpret_cast<EnterFn>(Resolve(addresses_->flow.sceneEnter.va, image_))(machine);
}

} // namespace sfxt::game
