#include "game/VersusRematch.hxx"

#include <windows.h>

#include <cstring>

namespace sfxt::game {
namespace {

// A slot of an object's primary vftable: slot 0 is its first function (an object from the game, so the vtable is the
// loaded image's own, not a table entry to resolve).
template <class F> F VtableSlot(void* object, int slot)
{
	return reinterpret_cast<F>((*static_cast<void***>(object))[slot]);
}

// XG::SFTK::Battle::SystemMessage, as its constructor (C 0x423B70) writes it: the vftable, the name's std::string
// (16-byte inline buffer, then the size and the capacity), 0x1C bytes. "Restart" is seven characters, so the name stays
// in the buffer and the message owns nothing to free.
struct SystemMessage {
	void* vftable;
	char text[16];
	unsigned size;
	unsigned capacity;
};
static_assert(sizeof(SystemMessage) == 0x1C, "the game's SystemMessage is the fields of C 0x423B70");

// Slots of XG::SFTK::Battle::Detail::System read by name in the design (the end and the message dispatch). The
// destructor is slot 20 (BattleAddresses), so the class's slots are numbered from 0.
constexpr int kSystemFinished = 9, kSystemMessage = 10;

} // namespace

bool BattleFinished(void* system)
{
	if (!system) return false;
	return VtableSlot<int(__thiscall*)(void*)>(system, kSystemFinished)(system) != 0;
}

bool PostBattleRestart(void* system, const BattleAddresses& addresses)
{
	if (!system || !addresses.objects.systemMessage.Present()) return false;
	const std::uintptr_t vftable = reinterpret_cast<std::uintptr_t>(Resolve(addresses.objects.systemMessage.va, MainImage()));
	SystemMessage message{};
	message.vftable = reinterpret_cast<void*>(vftable);
	std::memcpy(message.text, "Restart", 7);
	message.size = 7;
	message.capacity = 15;
	VtableSlot<void(__thiscall*)(void*, void*)>(system, kSystemMessage)(system, &message);
	return true;
}

} // namespace sfxt::game
