#pragma once

// The battle's pads under rollback (docs/design/EMBER_ROLLBACK_CORE.md section 4.6; R29, R30), for an offline Versus
// battle: there is no online director, so the one input director reads every slot's pad from the pad manager with its
// readPads (Input::Detail::Director, thiscall; S 0x828520 / C 0x823330) into +0x2C, four 32-bit words, and the update
// after next acts on them (the director's own one-frame lag, part of the deterministic simulation).
//
// ReadLocal samples the game mapping without advancing the simulation. One FrameScope owns
// input for a simulated update: synchronised words at readPads OR the native ReplayIO decoder
// at padsPlayback, never both. Outside the scope Training can drive its own offline dummy.
//
// Re-implemented from FRaccie's src/sfxt/Sidecar.cxx (ReadPadsHook, LivePad, the GGPO pad injection; MIT, see LICENSE).

#include <array>
#include <cstdint>
#include <optional>

#include "game/BattleAddresses.hxx"
#include "game/HookSet.hxx"

namespace sfxt::game {

// The four director slots' pads for one frame. The battle's words are 32-bit but its values fit in 16 (the native wire cut
// them to 16 too), which is what GGPO carries.
struct SlotPads {
	std::array<std::uint16_t, 4> pad{};
	friend bool operator==(const SlotPads&, const SlotPads&) = default;
};

constexpr int kPadSlots = 4;
using PadWords = std::array<std::uint32_t, kPadSlots>;

class ReplayFeed {
public:
	virtual ~ReplayFeed() = default;
	// Empty: let the game's native decoder write the next input queue entry.
	virtual std::optional<SlotPads> Prepare(unsigned cursor) = 0;
};

class PadIo {
public:
	PadIo() = default;
	~PadIo();
	PadIo(const PadIo&) = delete;
	PadIo& operator=(const PadIo&) = delete;

	// The readPads detour, for the exe image at `image`. One owner per process: the detour reaches it through one static.
	void InstallInto(HookSet& hooks, const BattleAddresses& addresses, const void* image = MainImage());
	using Training = void (*)(PadWords&);
	static void SetTraining(Training owner);
	// Training also needs this hook when no rollback session can be installed.
	static void InstallPlayback(HookSet& hooks, const BattleAddresses& addresses, const void* image = MainImage());
	static bool PlaybackAvailable();

	// This machine's pad of director slot `slot` now, read from the battle's Input::Detail::Director
	// (BattleExtras::InputDetail): the game's own read, its low 16 bits.
	std::uint16_t ReadLocal(std::uint8_t* director, int slot);

	// One simulated frame with exactly one source.
	class FrameScope {
	public:
		FrameScope(PadIo& io, std::uint8_t* director, const SlotPads& pads, ReplayFeed* replay);
		~FrameScope();
		FrameScope(const FrameScope&) = delete;
		FrameScope& operator=(const FrameScope&) = delete;

	private:
		PadIo& io_;
	};

private:
	static PadIo* s_owner;
	static int __fastcall ReadPadsDetour(std::uint8_t* director, void* edx);
	static void* __fastcall PlaybackDetour(std::uint32_t* words, void*, void* replayDirector);
	ReplayFeed* replay_ = nullptr;

	void* readPads_ = nullptr;          // the trampoline once HookSet commits
	std::uint8_t* injectInto_ = nullptr; // inside a FrameScope: its director and pads
	const SlotPads* injecting_ = nullptr;
};

} // namespace sfxt::game
