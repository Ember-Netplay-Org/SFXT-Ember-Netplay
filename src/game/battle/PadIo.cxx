#include "game/battle/PadIo.hxx"

#include <cassert>
#include <cstring>

namespace sfxt::game {
namespace {

using ReadPadsFn = int(__thiscall*)(std::uint8_t* director);

// The director's pad words (four slots of 32 bits), and the window of its state the gap list saves (E1, BattleExtras):
// what a read outside the simulation must leave as it found it.
constexpr std::size_t kPads = 0x2C, kSlots = 4;
constexpr std::size_t kStateBegin = 0x10, kStateEnd = 0x100;

} // namespace

PadIo* PadIo::s_owner = nullptr;

PadIo::~PadIo() {
	if (s_owner == this) s_owner = nullptr;
}

void PadIo::InstallInto(HookSet& hooks, const BattleAddresses& a, const void* image) {
	assert(!s_owner && "PadIo: one owner per process");
	s_owner = this;
	readPads_ = Resolve(a.input.readPads.va, image);
	hooks.Attach(&readPads_, reinterpret_cast<void*>(&ReadPadsDetour), "input.readPads", a.input.readPads.prologue);
}

// R30: the input sent for a frame is read just before it, not a frame stale inside the last update (LivePad). The read is
// the game's own; everything it wrote is put back, so the simulation reads only what the session injects.
std::uint16_t PadIo::ReadLocal(std::uint8_t* director, int slot) {
	assert(director && slot >= 0 && static_cast<std::size_t>(slot) < kSlots);
	std::uint8_t state[kStateEnd - kStateBegin];
	std::memcpy(state, director + kStateBegin, sizeof state);
	reinterpret_cast<ReadPadsFn>(readPads_)(director);
	std::uint32_t pad;
	std::memcpy(&pad, director + kPads + 4 * static_cast<std::size_t>(slot), sizeof pad);
	std::memcpy(director + kStateBegin, state, sizeof state);
	return static_cast<std::uint16_t>(pad); // R29: the 16 bits GGPO carries
}

PadIo::InjectScope::InjectScope(PadIo& io, std::uint8_t* director, const SlotPads& pads) : io_(io) {
	assert(!io_.injecting_ && "PadIo: one simulated frame at a time");
	io_.injectInto_ = director;
	io_.injecting_ = &pads;
}

PadIo::InjectScope::~InjectScope() {
	io_.injectInto_ = nullptr;
	io_.injecting_ = nullptr;
}

// The game's read runs (the pad manager's side of it stays the game's), then the frame's pads replace what it read.
int __fastcall PadIo::ReadPadsDetour(std::uint8_t* director, void*) {
	PadIo& self = *s_owner;
	const int result = reinterpret_cast<ReadPadsFn>(self.readPads_)(director);
	if (self.injecting_ && director == self.injectInto_) {
		for (std::size_t slot = 0; slot < kSlots; ++slot) {
			const std::uint32_t pad = self.injecting_->pad[slot];
			std::memcpy(director + kPads + 4 * slot, &pad, sizeof pad);
		}
	}
	return result;
}

} // namespace sfxt::game
