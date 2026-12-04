#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "EffectBuild.hxx"
#include "VfxContainer.hxx"

// Dead Vfx objects stay in their container until no restore can reach their death (design 4.3 and 8.d).
//
// A Vfx object (XG::SFTK::Battle::Vfx::Impl::Actor) owns one Eva effect. Every frame the container's VfxDelete task
// (Container::vf14, S 0x87B720 / C 0x876550) asks each listed object's alive getter (slot 15, S 0x49BE40 / C 0x49C650)
// and reclaims the dead ones: kill, which destroys the effect, unlink, slot back. If that happens on frame D and a
// restore goes back to R < D, EffectState brings the effect back as live but no object points at it any more (an
// orphan, one per effect end, until the 256-effect pool runs dry), and the container's memento brings the object back
// alive without its effect. So while the container reclaims, the getter answers "alive" for a listed object that died
// fewer than kHoldFrames frames ago. A dead object is inert: the update tasks and the draw read the alive word
// themselves, not the getter. A restore rewrites the alive word (the container's arena copy), so an object alive at R
// simply runs again; deaths noted from R on are forgotten, and a death the corrected timeline repeats is noted again.
//
// Only the reclaim's list pass asks about candidates: the objects on the container's live lists when its reclaim starts
// (the caller's business, BattleEffects). The same reclaim then walks its group rings and asks the getter again, about
// objects that may have left the lists long ago, only to count them; those answers are the plain truth and note
// nothing. (Before 2026-12-04 every answer went through the hold: the ring pass noted a new death for an object the list
// pass had just reclaimed, and a "reclaim" of it kHoldFrames later that never happened; its owed kill gave a slot back
// twice. Desktop synctest, ELV/0: Container #1's next free reached -1 at 1120 and the arena differed at 1484.)
//
// Holding only defers the problem: the reclaim itself (kill, unlink, slot back) is not undone by a restore either, so a
// restore to a frame at or before the update that reclaimed an object brings its arena slice back as the dead, unkilled
// object it was, while the object stays off the list, so the replay never kills it again and its slice and its effect
// differ from the first play's (the first in-game synctest, Windows desktop, 2026-12-03: a replay at frame 931
// "differed" in Vfx::Impl::Container #3's arena, the slot of the object reclaimed in update 930). So the reclaims of the
// window are remembered too, and after a restore to R the replay of each reclaim's update at or after R owes its kill
// (TakeOwedKills). A kill is owed to one incarnation: the object's address (pooled objects keep theirs from spawn to
// spawn) with its spawn id. The caller kills only when the slot still carries that incarnation, dead, on no live list:
// an object the restore put back on a list (one born after R, spawned again by the replay) is reclaimed by the replay
// itself.
//
// The containers' reclaims run as tasks of the battle's job lists, which the game hands to its worker threads, several at
// once (the first in-game synctest, desktop, 2026-12-03: a reclaim's own getter call answered "dead" while another
// container's reclaim had just ended); inside a driven update SimFrame runs them on the game thread, one after another.
// VfxReclaim itself is single-threaded: its owner calls it from the game thread only (BattleEffects), and an owed kill is
// handed only to the reclaim of the container the object was reclaimed from.
//
// Frames are the saved states' numbers: the update that runs from the state saved for frame F is "the update of F", and
// a death noted in it was alive in that state. VfxReclaim is the policy alone (no game memory), so the tests drive it
// directly; BattleEffects writes the two vftable slots that ask it (design 9.4).
namespace sfxt::game {

using VfxObject = std::uintptr_t;    // a Vfx::Impl::Actor's address
using VfxContainer = std::uintptr_t; // a Vfx::Impl::Container's address

// One life of a pooled Vfx object: its address and the spawn id it carries for that life (slot 13).
struct VfxIncarnation {
	VfxObject object = 0;
	std::int32_t spawnId = 0;
	bool operator==(const VfxIncarnation&) const = default;
};

// What the replay did with an owed kill.
enum class OwedKill : std::uint8_t {
	Killed,         // killed and its slot given back, as the first play's reclaim did
	KilledSlotFree, // killed; its slot was already free (a bookkeeping restore left the stack as it was)
	KilledNotGiven, // killed; its slot could not be given back (the stack not the container's, or not its object)
	Relisted,       // the object is on a live list again: the replay's own reclaim handles it
	Replaced,       // the slot holds another incarnation, or the object is alive: nothing done
};
struct OwedKillCounts {
	std::uint32_t killed = 0, killedSlotFree = 0, killedNotGiven = 0, relisted = 0, replaced = 0;
};

// One container's reclaim in progress: its candidates, the objects on the container's live lists when it started (the
// caller lists them). Only the list pass asks about them; the group pass asks about objects that may have left the lists
// long ago.
class VfxReclaimPass {
public:
	void Begin(VfxContainer container) {
		container_ = container;
		count_ = 0;
		overflowed_ = false;
	}
	void Add(VfxObject object) {
		if (count_ < candidates_.size()) candidates_[count_++] = object;
		else overflowed_ = true;
	}
	bool Overflowed() const { return overflowed_; } // more listed objects than a container holds: the lists are not sound
	void End() { container_ = 0; }
	VfxContainer Container() const { return container_; } // 0: no reclaim in progress
	bool Has(VfxObject object) const { return Find(object) != count_; }
	// The list pass let the object go: it is off the lists now.
	void Drop(VfxObject object) {
		const std::size_t at = Find(object);
		if (at != count_) candidates_[at] = candidates_[--count_];
	}

private:
	std::size_t Find(VfxObject object) const {
		std::size_t i = 0;
		while (i < count_ && candidates_[i] != object) ++i;
		return i;
	}
	VfxContainer container_ = 0;
	std::array<VfxObject, vfx_container::kMaxCapacity> candidates_{}; // a container holds no more objects
	std::size_t count_ = 0;
	bool overflowed_ = false;
};

class VfxReclaim {
public:
	static constexpr std::uint32_t kHoldFrames = kRollbackWindowFrames;
	// Deaths held at once: 16 frames of deaths across every container. Past it a death is reclaimed at once (the game's
	// behaviour for that object, counted in Overflows) rather than growing anything on the sim thread.
	static constexpr std::size_t kMaxHeld = 512;

	// Before every battle update, live or re-simulated: the frame whose saved state it starts from.
	void BeginUpdate(std::uint32_t frame) { frame_ = frame; }
	// The getter's answer about a candidate of `container`'s list pass: true keeps the object (reported alive); false
	// lets the game reclaim it now (remembered for the window).
	bool KeepAlive(VfxContainer container, VfxIncarnation object, bool alive);
	// The getter's answer inside `pass`: the hold for a candidate (one let go leaves the candidates), the truth for any
	// other object (noted nowhere).
	bool Answer(VfxReclaimPass& pass, VfxIncarnation object, bool alive) {
		if (!pass.Has(object.object)) return alive;
		if (KeepAlive(pass.Container(), object, alive)) return true;
		pass.Drop(object.object);
		return false;
	}
	// A restore of the state saved for `frame`: the deaths noted in that frame's update or later did not happen, and the
	// reclaims of those updates owe their kills again.
	void Restored(std::uint32_t frame);
	// Inside the update BeginUpdate named, before `container`'s reclaim: take(incarnation) for every reclaim of this
	// update by that container a restore made owed, each once. The caller reports each one's outcome (CountOwedKill).
	template <class F> void TakeOwedKills(VfxContainer container, F&& take) {
		for (std::size_t i = 0; i < reclaimCount_; ++i) {
			Reclaim& r = reclaims_[i];
			if (!r.owed || r.frame != frame_ || r.container != container) continue;
			r.owed = false;
			take(r.object);
		}
	}
	void CountOwedKill(OwedKill outcome);
	// A new battle, a container reset (Container::vf5) or kill-all (Container::vf23(1)): no death is held, no reclaim owed.
	void Clear() {
		count_ = reclaimCount_ = 0;
		owedKills_ = {};
	}

	std::size_t Held() const { return count_; }
	std::uint32_t Overflows() const { return overflows_; }
	const OwedKillCounts& OwedKills() const { return owedKills_; }
	// Every reclaim the game made through the getter so far (the lab's trace).
	std::uint32_t Reclaims() const { return reclaimsTotal_; }

private:
	struct Death {
		VfxIncarnation object;
		std::uint32_t frame;
	};
	// One reclaim of the window: the update it happened in, and whether a restore made its kill owed again.
	struct Reclaim {
		VfxContainer container;
		VfxIncarnation object;
		std::uint32_t frame;
		bool owed;
	};
	static constexpr std::size_t kMaxReclaims = 512;

	Death* Find(VfxIncarnation object);
	void Erase(Death* death) { *death = held_[--count_]; }
	// The game reclaims the object now (the getter answered "dead"): remembered for the window.
	bool Reclaimed(VfxContainer container, VfxIncarnation object);

	std::array<Death, kMaxHeld> held_{};
	std::size_t count_ = 0;
	std::uint32_t frame_ = 0;
	std::uint32_t overflows_ = 0;
	std::array<Reclaim, kMaxReclaims> reclaims_{};
	std::size_t reclaimCount_ = 0;
	OwedKillCounts owedKills_;
	std::uint32_t reclaimsTotal_ = 0;
};

} // namespace sfxt::game
