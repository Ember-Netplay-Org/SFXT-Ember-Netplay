#include "game/battle/PadIo.hxx"

#include <cassert>
#include <algorithm>
#include <cstring>

#include "game/battle/BattleExtras.hxx"
#include "game/battle/ReplayIo.hxx"

namespace sfxt::game {
namespace {

using ReadPadsFn = int(__thiscall*)(std::uint8_t* director);

// The director's pad words (four slots of 32 bits).
constexpr std::size_t kPads = 0x2C, kSlots = 4;

} // namespace

PadIo* PadIo::s_owner = nullptr;
static PadIo::Training s_training = nullptr;
static void* s_playback = nullptr;
static const HookSet* s_playbackHooks = nullptr;

bool PadIo::PlaybackAvailable() { return s_playbackHooks && s_playbackHooks->Committed(); }

void PadIo::SetTraining(Training owner) { s_training = owner; }

PadIo::~PadIo() {
	if (s_owner == this) s_owner = nullptr;
}

void PadIo::InstallInto(HookSet& hooks, const BattleAddresses& a, const void* image) {
	assert(!s_owner && "PadIo: one owner per process");
	s_owner = this;
	readPads_ = Resolve(a.input.readPads.va, image);
	hooks.Attach(&readPads_, reinterpret_cast<void*>(&ReadPadsDetour), "input.readPads", a.input.readPads.prologue);
}

void PadIo::InstallPlayback(HookSet& hooks, const BattleAddresses& a, const void* image) {
	const Code& playback = a.replay.padsPlayback;
	if (!playback.Present()) return;
	s_playbackHooks = &hooks;
	s_playback = Resolve(playback.va, image);
	hooks.Attach(&s_playback, reinterpret_cast<void*>(&PlaybackDetour), "replay.padsPlayback", playback.prologue);
}

// R30: the input sent for a frame is read just before it, not a frame stale inside the last update (LivePad). The read is
// the game's own; everything it wrote is put back, so the simulation reads only what the session injects.
std::uint16_t PadIo::ReadLocal(std::uint8_t* director, int slot) {
	assert(director && slot >= 0 && static_cast<std::size_t>(slot) < kSlots);
	std::uint8_t state[kInputWindowEnd - kInputWindowBegin]; // E1: what the simulation reads of the director
	std::memcpy(state, director + kInputWindowBegin, sizeof state);
	reinterpret_cast<ReadPadsFn>(readPads_)(director);
	std::uint32_t pad;
	std::memcpy(&pad, director + kPads + 4 * static_cast<std::size_t>(slot), sizeof pad);
	std::memcpy(director + kInputWindowBegin, state, sizeof state);
	return static_cast<std::uint16_t>(pad); // R29: the 16 bits GGPO carries
}

PadIo::FrameScope::FrameScope(PadIo& io, std::uint8_t* director, const SlotPads& pads, ReplayFeed* replay) : io_(io) {
	assert(!io_.injecting_ && !io_.replay_ && "PadIo: one simulated frame at a time");
	io_.replay_ = replay;
	if (!replay) {
		io_.injectInto_ = director;
		io_.injecting_ = &pads;
	}
}

PadIo::FrameScope::~FrameScope() {
	io_.injectInto_ = nullptr;
	io_.injecting_ = nullptr;
	io_.replay_ = nullptr;
}

void* __fastcall PadIo::PlaybackDetour(std::uint32_t* words, void*, void* director) {
	auto* replay = s_owner ? s_owner->replay_ : nullptr;
	const auto replacement = replay ? replay->Prepare(ReplayIo::Cursor(director)) : std::nullopt;
	using Decode = void*(__thiscall*)(std::uint32_t*, void*);
	void* result = reinterpret_cast<Decode>(s_playback)(words, director);
	if (replacement) std::copy(replacement->pad.begin(), replacement->pad.end(), words);
	else if (!replay && s_training) {
		PadWords frame;
		std::memcpy(frame.data(), words, sizeof frame);
		s_training(frame);
		std::memcpy(words, frame.data(), sizeof frame);
	}
	return result;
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
