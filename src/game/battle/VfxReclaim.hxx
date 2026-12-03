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
// Holding only defers the problem: the reclaim itself (kill, unlink, slot back) is not undone by a restore either, so a
// restore to a frame at or before the update that reclaimed an object brings its arena slice back as the dead, unkilled
// object it was, while the object stays off the list, so the replay never kills it again and its slice and its effect
// differ from the first play's (the first in-game synctest, Windows desktop, 2026-12-03: a replay at frame 931
// "differed" in Vfx::Impl::Container #3's arena, the slot of the object reclaimed in update 930). So the reclaims of the
// window are remembered too, and after a restore to R the replay of each reclaim's update at or after R owes its kill
// (TakeOwedKills): the object is killed again as the first play killed it (its slice reset, its effect released), and
// left unlinked, as it is.
//
// The containers' reclaims run as tasks of the battle's job lists, on the job manager's worker threads, several at once
// (the first in-game synctest, desktop, 2026-12-03: a reclaim's own getter call answered "dead" while another container's
// reclaim had just ended). VfxReclaim itself is single-threaded: its owner serialises every call (BattleEffects), and an
// owed kill is handed only to the reclaim of the container the object is listed in.
//
// Frames are the saved states' numbers: the update that runs from the state saved for frame F is "the update of F", and
// a death noted in it was alive in that state. VfxReclaim is the policy alone (no game memory), so the tests drive it
// directly; BattleEffects writes the two vftable slots that ask it (design 9.4).
namespace sfxt::game {

using VfxObject = std::uintptr_t;    // a Vfx::Impl::Actor's address
using VfxContainer = std::uintptr_t; // a Vfx::Impl::Container's address

class VfxReclaim {
public:
	static constexpr std::uint32_t kHoldFrames = kRollbackWindowFrames;
	// Deaths held at once: 16 frames of deaths across every container. Past it a death is reclaimed at once (the game's
	// behaviour for that object, counted in Overflows) rather than growing anything on the sim thread.
	static constexpr std::size_t kMaxHeld = 512;

	// Before every battle update, live or re-simulated: the frame whose saved state it starts from.
	void BeginUpdate(std::uint32_t frame) { frame_ = frame; }
	// The getter's answer while `container` reclaims: true keeps the object (reported alive).
	bool KeepAlive(VfxContainer container, VfxObject object, bool alive);
	// A restore of the state saved for `frame`: the deaths noted in that frame's update or later did not happen, and the
	// reclaims of those updates owe their kills again.
	void Restored(std::uint32_t frame);
	// Inside the update BeginUpdate named, before `container`'s reclaim: kill(object) for every reclaim of this update by
	// that container a restore made owed, each once.
	template <class F> void TakeOwedKills(VfxContainer container, F&& kill) {
		for (std::size_t i = 0; i < reclaimCount_; ++i) {
			Reclaim& r = reclaims_[i];
			if (!r.owed || r.frame != frame_ || r.container != container) continue;
			r.owed = false;
			++killsRepeated_;
			kill(r.object);
		}
	}
	// A new battle, a container reset (Container::vf5) or kill-all (Container::vf23(1)): no death is held, no reclaim owed.
	void Clear() { count_ = reclaimCount_ = 0; }

	std::size_t Held() const { return count_; }
	std::uint32_t Overflows() const { return overflows_; }
	std::uint32_t KillsRepeated() const { return killsRepeated_; }
	// Every reclaim the game made through the getter so far (the lab's trace).
	std::uint32_t Reclaims() const { return reclaimsTotal_; }

private:
	struct Death {
		VfxObject object;
		std::uint32_t frame;
	};
	// One reclaim of the window: the update it happened in, and whether a restore made its kill owed again.
	struct Reclaim {
		VfxContainer container;
		VfxObject object;
		std::uint32_t frame;
		bool owed;
	};
	static constexpr std::size_t kMaxReclaims = 512;

	Death* Find(VfxObject object);
	void Erase(Death* death) { *death = held_[--count_]; }
	// The game reclaims the object now (the getter answered "dead"): remembered for the window.
	bool Reclaimed(VfxContainer container, VfxObject object);

	std::array<Death, kMaxHeld> held_{};
	std::size_t count_ = 0;
	std::uint32_t frame_ = 0;
	std::uint32_t overflows_ = 0;
	std::array<Reclaim, kMaxReclaims> reclaims_{};
	std::size_t reclaimCount_ = 0;
	std::uint32_t killsRepeated_ = 0;
	std::uint32_t reclaimsTotal_ = 0;
};


} // namespace sfxt::game
