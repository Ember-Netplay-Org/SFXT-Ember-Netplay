#pragma once

// Every Vfx object's link to its effect, saved with each frame and put back with the effect's engine: a particle visual's
// to its Eva effect (EffectState), a trace visual's to its sword trail (TraceState).
//
// A Vfx object (Vfx::Impl::Actor) draws its effect through its ParticleVisualComponent (BattleAddresses
// objects.vfxParticleVisual), which keeps the link in three words of its own: +0x104 the effect's resource index, +0x108
// the EmEffectEcb, +0x10C a shared_ptr control block for it with a no-op deleter. The spawn (slot 5, S 0x86FC50) releases
// the old link and makes the new one; the kill (slot 17, S 0x86FA10, from Actor::vf11) destroys the Ecb
// (EmEffect::vf6), frees the control block and clears all three; the age step (slot 9, S 0x86FFC0) answers "dead" for an
// object without one, and the draw (slot 4) draws nothing. The component's memento (VisualComponent vf24/vf25, S
// 0x49EDE0) records only the elapsed frames (+0xE0, in the container's arena), so no memento holds the link.
//
// So before this module a restore put the pools back (the effect live again) and the objects back (their arena) but not
// the link between them: an object killed after the frame came back without its effect (dead at once in the replay: the
// Vfx "alive byte" stops; nothing drawn: missing effects), and the replay's kill of it (VfxReclaim's owed kill) destroyed
// nothing, so its effect stayed live with no owner (desktop synctest, MSR/0, a full match at N = 1, 2026-12-04: the pool
// at 256 of 256 most of the match against a peak of 49 without loads; the Eva pools of a first play and its replay
// differed after 826 of 8146 replays).
//
// A trace visual (Vfx::Impl::TraceVisualComponent, a sword trail: objects.vfxTraceVisual) links to its trace in the same
// three words (+0x108 the trace's control block; spawn slot 5 S 0x86ECF0 sets them through the same no-op-deleter
// shared_ptr, kill slot 17 S 0x86E740 destroys the trace and clears them), and needs its link back for the same reasons.
//
// Every visual (whatever its class: the object's +0x60 is a weak_ptr to it, S 0x49CAA0) also keeps a cancel request at
// +0xB8 that no memento holds: Container::vf22 (S 0x87C1B0) sets it on the objects a fighter's cancelled move owns, and the
// "VfxCancel" task (Vfx::Impl::Manager::vf12 -> Container::vf13, S 0x87C880) stops each requested object in the next update
// (S 0x876A60: dead at once, or fading). A request made in the first play's update of F + 1 survived a restore to F, so the
// replay of F stopped the object one update early (desktop synctest, MSR/0, N = 2, frame 4879: Container #10's slot dead a
// frame early; at depth 1 the update that makes the request is the one replayed). The request is put back with every
// restore.
//
// Each visual's link is put back only when its engine's pools were (RestoreResult::Restored): the saved effect is then
// live again, exactly as saved. A link that changes is written as {resource, Ecb} with no control block: only the spawn
// and the kill read +0x10C, and both take a null one (the kill then destroys the Ecb as usual); a control block the restore replaces is
// released as the game releases one (its uses, then its weak count; its deleter is the no-op), never written back, since a
// block released after the frame is freed memory. Game thread, between updates. Game code is called only to release a
// control block (its own vftable).

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "game/battle/BattleObjects.hxx"
#include "game/battle/EffectBuild.hxx"

namespace sfxt::game {

namespace particle_visual {
constexpr std::size_t kResource = 0x104, kEcb = 0x108, kControl = 0x10C;
} // namespace particle_visual

// A Vfx object's visual, any class: the object's weak_ptr to it, and the visual's cancel request.
namespace vfx_visual {
constexpr std::size_t kVisual = 0x60, kCancel = 0xB8;
} // namespace vfx_visual

struct VfxEffectLink {
	std::int32_t resource = -1;
	std::uint32_t ecb = 0, control = 0;
	bool SameEffect(const VfxEffectLink& o) const { return resource == o.resource && ecb == o.ecb; }
};

struct VfxEffectLinksRestore {
	int written = 0;  // links put back (an object killed after the frame, or one whose link changed)
	int released = 0; // of them, control blocks of a link made after the frame, released
	int gone = 0;     // saved components no longer visuals of their kind: left as they are
	int cancels = 0;  // cancel requests put back (made or carried out after the frame)
	int unkept = 0;   // restores of a frame that held more objects than a save keeps (kMaxLinks, kMaxObjects)
	VfxEffectLinksRestore& operator+=(const VfxEffectLinksRestore& o) {
		written += o.written, released += o.released, gone += o.gone, cancels += o.cancels, unkept += o.unkept;
		return *this;
	}
};

class VfxEffectLinks {
public:
	static constexpr std::size_t kMaxObjects = 32 * 128;      // 32 containers of at most 128 objects
	static constexpr std::size_t kMaxLinks = kMaxObjects * 2; // two visuals each at most

	// The two kinds of visual, each with its own engine.
	enum class Kind : std::uint8_t { Particle, Trace };
	static constexpr std::size_t kKinds = 2;
	using Engines = std::array<bool, kKinds>; // per kind: its engine's pools were restored

	VfxEffectLinks();
	// The links of every object of every Vfx container of `s` (each container's owner array: listed or not), for `frame`.
	void Save(std::uint32_t frame, const BattleSystem& s);
	// The links saved for `frame` back, of the kinds whose engine restored that frame.
	VfxEffectLinksRestore Restore(std::uint32_t frame, Engines restored);
	void Clear();

	static VfxEffectLink Read(std::uintptr_t visual);

private:
	struct Entry {
		std::uint32_t visual = 0;
		Kind kind = Kind::Particle;
		VfxEffectLink link;
	};
	struct Cancel {
		std::uint32_t visual = 0;
		std::uint32_t requested = 0;
	};
	struct Frame {
		std::uint32_t frame = 0;
		bool saved = false;
		bool overflowed = false; // more objects or links than kept
		std::size_t count = 0, cancelCount = 0;
		std::vector<Entry> entries;
		std::vector<Cancel> cancels;
	};

	std::vector<Frame> ring_;
	std::array<std::uintptr_t, kKinds> vtables_{}; // per kind, the visual's vftable
};

} // namespace sfxt::game
