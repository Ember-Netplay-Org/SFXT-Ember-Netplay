#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "EffectBuild.hxx"

// Dead Vfx objects stay in their container until no restore can reach their death (design 4.3 and 8.d).
//
// A Vfx object (XG::SFTK::Battle::Vfx::Impl::Actor) owns one Eva effect. Every frame the container's VfxDelete task
// (Container::vf14, S 0x87B720 / C 0x876550) asks each listed object's alive getter (slot 15, S 0x49BE40 / C 0x49C650)
// and reclaims the dead ones: kill, which destroys the effect, unlink, slot back. If that happens on frame D and a
// restore goes back to R < D, EffectState brings the effect back as live but no object points at it any more (an
// orphan, one per effect end, until the 256-effect pool runs dry), and the container's memento brings the object back
// alive without its effect. So while the container reclaims, the getter answers "alive" for an object that died fewer
// than kHoldFrames frames ago. A dead object is inert: the update tasks and the draw read the alive word themselves,
// not the getter. A restore rewrites the alive word (the container's arena copy), so an object alive at R simply runs
// again; deaths noted from R on are forgotten, and a death the corrected timeline repeats is noted again.
//
// Frames are the saved states' numbers: the update that runs from the state saved for frame F is "the update of F", and
// a death noted in it was alive in that state. VfxReclaim is the policy alone (no game memory), so the tests drive it
// directly; the two shims below are what the follow-up writes into the two vftable slots (design 9.4).
namespace sfxt::game {

using VfxObject = std::uintptr_t; // a Vfx::Impl::Actor's address

class VfxReclaim {
public:
	static constexpr std::uint32_t kHoldFrames = kRollbackWindowFrames;
	// Deaths held at once: 16 frames of deaths across every container. Past it a death is reclaimed at once (the game's
	// behaviour for that object, counted in Overflows) rather than growing anything on the sim thread.
	static constexpr std::size_t kMaxHeld = 512;

	// Before every battle update, live or re-simulated: the frame whose saved state it starts from.
	void BeginUpdate(std::uint32_t frame) { frame_ = frame; }
	// The getter's answer while the container reclaims: true keeps the object (reported alive).
	bool KeepAlive(VfxObject object, bool alive);
	// A restore of the state saved for `frame`: the deaths noted in that frame's update or later did not happen.
	void Restored(std::uint32_t frame);
	// A new battle, a container reset (Container::vf5) or kill-all (Container::vf23(1)): no death is held.
	void Clear() { count_ = 0; }

	std::size_t Held() const { return count_; }
	std::uint32_t Overflows() const { return overflows_; }

private:
	struct Death {
		VfxObject object;
		std::uint32_t frame;
	};
	Death* Find(VfxObject object);
	void Erase(Death* death) { *death = held_[--count_]; }

	std::array<Death, kMaxHeld> held_{};
	std::size_t count_ = 0;
	std::uint32_t frame_ = 0;
	std::uint32_t overflows_ = 0;
};

#if defined(_WIN32) && defined(_M_IX86)
using ContainerReclaim = int(__thiscall*)(void* container);
using VfxAliveGetter = int(__thiscall*)(void* actor);
// Gives the shims the policy and the game's two originals (none null), before the slots are written.
void BindVfxReclaimHooks(VfxReclaim& policy, ContainerReclaim reclaim, VfxAliveGetter alive);
// Container::vf14's replacement (container vftable slot 14): the game's reclaim, with the getter answering for the policy.
int __fastcall ReclaimShim(void* container, void* edx);
// Vfx::Impl::Actor::vf15's replacement (actor vftable slot 15): the game's own answer outside a reclaim.
int __fastcall AliveShim(void* actor, void* edx);
#endif

} // namespace sfxt::game
