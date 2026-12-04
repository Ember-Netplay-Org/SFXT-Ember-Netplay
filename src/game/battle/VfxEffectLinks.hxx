#pragma once

// Every Vfx object's link to its Eva effect, saved with each frame and put back with the effect pools (EffectState).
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
// The link is put back only when the pools were (RestoreResult::Restored): the saved Ecb is then live in the pool again,
// exactly as saved. A link that changes is written as {resource, Ecb} with no control block: only the spawn and the kill
// read +0x10C, and both take a null one (the kill then destroys the Ecb as usual); a control block the restore replaces is
// released as the game releases one (its uses, then its weak count; its deleter is the no-op), never written back, since a
// block released after the frame is freed memory. Game thread, between updates. Game code is called only to release a
// control block (its own vftable).

#include <cstddef>
#include <cstdint>
#include <vector>

#include "game/battle/BattleObjects.hxx"
#include "game/battle/EffectBuild.hxx"

namespace sfxt::game {

namespace particle_visual {
constexpr std::size_t kResource = 0x104, kEcb = 0x108, kControl = 0x10C;
} // namespace particle_visual

struct VfxEffectLink {
	std::int32_t resource = -1;
	std::uint32_t ecb = 0, control = 0;
	bool SameEffect(const VfxEffectLink& o) const { return resource == o.resource && ecb == o.ecb; }
};

struct VfxEffectLinksRestore {
	int written = 0;  // links put back (an object killed after the frame, or one whose link changed)
	int released = 0; // of them, control blocks of a link made after the frame, released
	int gone = 0;     // saved components no longer particle visuals: left as they are
	VfxEffectLinksRestore& operator+=(const VfxEffectLinksRestore& o) {
		written += o.written, released += o.released, gone += o.gone;
		return *this;
	}
};

class VfxEffectLinks {
public:
	static constexpr std::size_t kMaxLinks = 32 * 128; // 32 containers of at most 128 objects

	VfxEffectLinks();
	// The links of every object of every Vfx container of `s` (each container's owner array: listed or not), for `frame`.
	void Save(std::uint32_t frame, const BattleSystem& s);
	// The links saved for `frame` back. Call only after the pools of that frame were restored.
	VfxEffectLinksRestore Restore(std::uint32_t frame);
	void Clear();

	static VfxEffectLink Read(std::uintptr_t visual);

private:
	struct Entry {
		std::uint32_t visual = 0;
		VfxEffectLink link;
	};
	struct Frame {
		std::uint32_t frame = 0;
		bool saved = false;
		std::size_t count = 0;
		std::vector<Entry> entries;
	};

	std::vector<Frame> ring_;
	std::uintptr_t visualVtable_ = 0;
};

} // namespace sfxt::game
