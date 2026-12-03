#pragma once

// What GGPO's save buffers point at (docs/design/EMBER_ROLLBACK_CORE.md
// section 2.3): one entry per game save slot, preallocated, so no save
// allocates and GGPO never owns memory. The game keeps the state itself, in
// its slot `index` (BattleGame::Save); the entry says which slot and frame.
//
// GGPO keeps at most MAX_PREDICTION_FRAMES + 1 saves (the frames a rollback
// can reach, and the newest) and frees a frame's old save before it saves the
// frame again, so kSlots = MAX_PREDICTION_FRAMES + 2 always has one free. A
// full pool therefore means GGPO and the session disagree about the saves,
// and the session aborts ("rollback buffer full", as SF4).
//
// Pointers GGPO hands back are checked, never trusted (SF4's free_buffer
// rule): a stale or foreign pointer would otherwise load or free a slot it
// does not name. The inert token is what a session that has failed hands GGPO
// for each frame GGPO still saves: loading it touches nothing and freeing it
// is ignored.

#include <ggponet.h>

#include <array>

namespace sfxt::netplay {

struct SaveSlot {
	bool used = false;
	int frame = -1; // GGPO's state frame of the save
	int index = -1; // the game's slot (BattleGame::Save)
};

class SavePool {
public:
	static constexpr int kSlots = GGPO_MAX_PREDICTION_FRAMES + 2;

	// What a pointer GGPO hands back is.
	enum class Buffer {
		Held,    // a slot of this pool, in use
		Inert,   // this pool's inert token
		Free,    // a slot of this pool, already free (a stale or repeated free)
		Foreign, // not this pool's at all
	};

	SavePool();
	SavePool(const SavePool&) = delete;
	SavePool& operator=(const SavePool&) = delete;

	// A free slot for `frame`'s save, or null when every slot is in use.
	SaveSlot* Acquire(int frame);
	Buffer Classify(const void* buffer) const;
	// The slot in use `buffer` names, or null (Classify says what it is).
	const SaveSlot* Held(const void* buffer) const;
	// GGPO's free_buffer: frees the slot `buffer` names if it is in use, and
	// says what `buffer` was, so the caller can report a bad free.
	Buffer Release(const void* buffer);
	// Every slot free: the session closed.
	void ReleaseAll();
	int InUse() const;

	unsigned char* Inert() { return &inert_; }
	// GGPO's buffer for a slot of this pool.
	static unsigned char* BufferOf(SaveSlot& slot) { return reinterpret_cast<unsigned char*>(&slot); }

private:
	// The slot `buffer` points at exactly, or -1.
	int IndexOf(const void* buffer) const;

	std::array<SaveSlot, kSlots> slots_{};
	unsigned char inert_ = 0;
};

} // namespace sfxt::netplay
