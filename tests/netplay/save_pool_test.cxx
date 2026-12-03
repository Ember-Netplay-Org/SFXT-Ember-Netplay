// SavePool (src/netplay/SavePool.hxx): the preallocated entries GGPO's save
// buffers point at, and the checks every pointer GGPO hands back goes through.

#include "netplay/SavePool.hxx"

#include "test_support.hxx"

#include <cstdio>

using sfxt::netplay::SavePool;
using sfxt::netplay::SaveSlot;
using Buffer = SavePool::Buffer;

namespace {

// GGPO keeps at most MAX_PREDICTION_FRAMES + 1 saves, so a pool of + 2 always
// has one free for the next; an 11th save is refused, not allocated.
void HoldsOneMoreThanGgpoKeeps()
{
	SavePool pool;
	CHECK_EQ(SavePool::kSlots, GGPO_MAX_PREDICTION_FRAMES + 2);
	for (int frame = 0; frame < SavePool::kSlots; ++frame) {
		SaveSlot* slot = pool.Acquire(frame);
		CHECK(slot != nullptr);
		CHECK_EQ(slot->frame, frame);
		CHECK_EQ(slot->index, frame); // the game's slot of each entry is fixed
	}
	CHECK_EQ(pool.InUse(), SavePool::kSlots);
	CHECK(pool.Acquire(SavePool::kSlots) == nullptr);
}

// A freed entry is the next one handed out, with its own index still.
void ReusesFreedEntries()
{
	SavePool pool;
	SaveSlot* first = pool.Acquire(0);
	SaveSlot* second = pool.Acquire(1);
	CHECK_EQ(pool.Release(SavePool::BufferOf(*first)), Buffer::Held);
	SaveSlot* again = pool.Acquire(7);
	CHECK(again == first);
	CHECK_EQ(again->frame, 7);
	CHECK_EQ(again->index, 0);
	CHECK(second->used);
}

// What a load or a free can be handed, told apart before anything is touched.
void ClassifiesEveryPointer()
{
	SavePool pool;
	SaveSlot* slot = pool.Acquire(3);
	unsigned char* buffer = SavePool::BufferOf(*slot);
	CHECK_EQ(pool.Classify(buffer), Buffer::Held);
	CHECK(pool.Held(buffer) == slot);
	CHECK_EQ(pool.Classify(pool.Inert()), Buffer::Inert);
	CHECK(pool.Held(pool.Inert()) == nullptr);

	SavePool other;
	SaveSlot* foreign = other.Acquire(3);
	CHECK_EQ(pool.Classify(SavePool::BufferOf(*foreign)), Buffer::Foreign);
	CHECK_EQ(pool.Classify(nullptr), Buffer::Foreign);
	CHECK_EQ(pool.Classify(buffer + 1), Buffer::Foreign); // inside a slot but not its start
	CHECK(pool.Held(buffer + 1) == nullptr);

	CHECK_EQ(pool.Release(buffer), Buffer::Held);
	CHECK_EQ(pool.Classify(buffer), Buffer::Free);
	CHECK(pool.Held(buffer) == nullptr);
}

// A repeated, inert or foreign free frees nothing and says what it was.
void BadFreesChangeNothing()
{
	SavePool pool;
	SaveSlot* slot = pool.Acquire(0);
	pool.Acquire(1);
	CHECK_EQ(pool.Release(SavePool::BufferOf(*slot)), Buffer::Held);
	CHECK_EQ(pool.Release(SavePool::BufferOf(*slot)), Buffer::Free);
	CHECK_EQ(pool.Release(pool.Inert()), Buffer::Inert);
	int outside = 0;
	CHECK_EQ(pool.Release(&outside), Buffer::Foreign);
	CHECK_EQ(pool.InUse(), 1);
}

void ReleaseAllFreesEverySlot()
{
	SavePool pool;
	for (int frame = 0; frame < 4; ++frame) pool.Acquire(frame);
	pool.ReleaseAll();
	CHECK_EQ(pool.InUse(), 0);
	CHECK(pool.Acquire(9) != nullptr);
}

} // namespace

int main()
{
	HoldsOneMoreThanGgpoKeeps();
	ReusesFreedEntries();
	ClassifiesEveryPointer();
	BadFreesChangeNothing();
	ReleaseAllFreesEverySlot();
	std::printf("save pool: passed\n");
	return 0;
}
