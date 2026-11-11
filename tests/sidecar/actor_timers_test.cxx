// The actor timers the sidecar saves beside the mementos (net/ActorTimers.hxx): the block covers every word the
// game's timer step writes and none the base memento or its vftable owns, and a rollback that saves and restores the
// block replays a projectile's timer exactly, where one that leaves it live (beta 4) runs it ahead by each rollback.
#include "net/ActorTimers.hxx"
#include "test_support.hxx"

#include <array>
#include <cstring>

using namespace sfxt::net;

namespace {

using Actor = std::array<unsigned char, 0x100>;

int Word(const Actor& a, std::size_t o) {
	int v;
	std::memcpy(&v, a.data() + o, 4);
	return v;
}

void SetWord(Actor& a, std::size_t o, int v) { std::memcpy(a.data() + o, &v, 4); }

// A projectile on its first frame: a 10-frame timer, as C 0x888620 sets one (+0x74 = frames << 16, +0x78 = 0).
Actor Spawned() {
	Actor a{};
	SetWord(a, kActorDuration, 10 << 16);
	SetWord(a, kActorDuration2, 40 << 16);
	return a;
}

void BlockCoversTheTimerStep() {
	for (std::size_t o : {kActorElapsed, kActorDuration, kActorExpired, kActorElapsed2, kActorDuration2, kActorExpired2, kActorToggle})
		CHECK(InActorTimers(o));
	CHECK(kActorTimersBegin >= kActorMementoEnd);        // the memento's words stay the memento's
	CHECK(kActorTimersBegin >= kActorMementoable + 4);  // and its vftable is never copied
	CHECK_EQ(kActorTimersEnd - kActorTimersBegin, std::size_t{0x44});
}

void StepFreezesAtTheDuration() {
	Actor a = Spawned();
	for (int f = 0; f < 9; ++f) AdvanceActorTimers(a.data(), 1 << 16);
	CHECK_EQ(Word(a, kActorExpired), 0);
	AdvanceActorTimers(a.data(), 1 << 16);
	CHECK_EQ(Word(a, kActorExpired), 1);
	CHECK_EQ(Word(a, kActorElapsed), 10 << 16);
	AdvanceActorTimers(a.data(), 0); // a frozen frame (time step 0) leaves it
	CHECK_EQ(Word(a, kActorToggle), 0);
}

// Live frames 0..7, a rollback to frame 4, then the replay of 4..7: the result must be the live frame 7's.
void RollbackReplaysTheTimer(bool saveBlock, bool expectSame) {
	Actor live = Spawned();
	std::array<Actor, 8> saved{};
	for (int f = 0; f < 8; ++f) {
		saved[f] = live;
		AdvanceActorTimers(live.data(), f == 2 ? 0x4000 : 1 << 16); // one slowed frame
	}
	const Actor expected = live;
	Actor replay = live;
	if (saveBlock)
		std::memcpy(replay.data() + kActorTimersBegin, saved[4].data() + kActorTimersBegin, kActorTimersEnd - kActorTimersBegin);
	for (int f = 4; f < 8; ++f) AdvanceActorTimers(replay.data(), 1 << 16);
	CHECK_EQ(replay == expected, expectSame);
	if (!saveBlock) CHECK_EQ(Word(replay, kActorExpired), 1); // the beta 4 desync: the timer ran out early
}

} // namespace

int main() {
	BlockCoversTheTimerStep();
	StepFreezesAtTheDuration();
	RollbackReplaysTheTimer(true, true);
	RollbackReplaysTheTimer(false, false);
	return 0;
}
