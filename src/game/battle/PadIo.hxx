#pragma once

// The battle's pads under rollback (docs/design/EMBER_ROLLBACK_CORE.md section 4.6; R29, R30), for an offline Versus
// battle: there is no online director, so the one input director reads every slot's pad from the pad manager with its
// readPads (Input::Detail::Director, thiscall; S 0x828520 / C 0x823330) into +0x2C, four 32-bit words, and the update
// after next acts on them (the director's own one-frame lag, part of the deterministic simulation).
//
// Two jobs. ReadLocal reads this machine's pad for GGPO before the frame, through the game's own readPads, and puts the
// director's state back as it was, so reading changes nothing the simulation sees. Inside an InjectScope (one simulated
// frame, SimFrame), every readPads of the battle's director is followed by the session's pads for every slot, the local
// one included: every machine feeds the battle the same synchronised input (R29). Outside one the detour passes
// straight through (offline battles, menus). Game thread only. Includes: Windows and Detours through HookSet.
//
// Re-implemented from FRaccie's src/sfxt/Sidecar.cxx (ReadPadsHook, LivePad, the GGPO pad injection; MIT, see LICENSE).

#include <array>
#include <cstdint>

#include "game/BattleAddresses.hxx"
#include "game/HookSet.hxx"

namespace sfxt::game {

// The four director slots' pads for one frame. The battle's words are 32-bit but its values fit in 16 (the native wire cut
// them to 16 too), which is what GGPO carries.
struct SlotPads {
	std::array<std::uint16_t, 4> pad{};
	friend bool operator==(const SlotPads&, const SlotPads&) = default;
};

class PadIo {
public:
	PadIo() = default;
	~PadIo();
	PadIo(const PadIo&) = delete;
	PadIo& operator=(const PadIo&) = delete;

	// The readPads detour, for the exe image at `image`. One owner per process: the detour reaches it through one static.
	void InstallInto(HookSet& hooks, const BattleAddresses& addresses, const void* image = MainImage());

	// This machine's pad of director slot `slot` now, read from the battle's Input::Detail::Director
	// (BattleExtras::InputDetail): the game's own read, its low 16 bits.
	std::uint16_t ReadLocal(std::uint8_t* director, int slot);

	// One simulated frame: `director` reads `pads`.
	class InjectScope {
	public:
		InjectScope(PadIo& io, std::uint8_t* director, const SlotPads& pads);
		~InjectScope();
		InjectScope(const InjectScope&) = delete;
		InjectScope& operator=(const InjectScope&) = delete;

	private:
		PadIo& io_;
	};

private:
	static PadIo* s_owner;
	static int __fastcall ReadPadsDetour(std::uint8_t* director, void* edx);

	void* readPads_ = nullptr;          // the trampoline once HookSet commits
	std::uint8_t* injectInto_ = nullptr; // inside an InjectScope: its director and pads
	const SlotPads* injecting_ = nullptr;
};

} // namespace sfxt::game
