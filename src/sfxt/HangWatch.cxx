// The hang watchdog (HangWatch.hxx).
#include "HangWatch.hxx"

#include <windows.h>

#include <cstring>

#include "Sfxt.hxx"
#include "StackScan.hxx"
#include "game/FramePart.hxx"

namespace sfxt::hang {

namespace {

constexpr int kStuckSeconds = 5;

BattlePhaseName s_battlePhase;
std::uint32_t s_copied[stack::kWords]; // only the watchdog's thread uses it

// The game thread's registers and a copy of its stack while it is suspended: nothing that takes a lock (the log's queue,
// the heap, the loader's) the game thread may hold. The lines come after it runs again. Words copied, or -1.
int Snapshot(HANDLE thread, CONTEXT& c) {
	c.ContextFlags = CONTEXT_FULL;
	if (SuspendThread(thread) == static_cast<DWORD>(-1)) return -1;
	int words = -1;
	if (GetThreadContext(thread, &c)) {
		const std::uint32_t* stack = nullptr;
		words = stack::Words(c.Esp, stack);
		std::memcpy(s_copied, stack, static_cast<std::size_t>(words) * sizeof(std::uint32_t));
	}
	ResumeThread(thread);
	return words;
}

void LogStall(const CONTEXT& c, int words, game::FramePart part, long updates, long frameEnds) {
	char at[160];
	stack::Name(c.Eip, at, sizeof at);
	const char* phase = s_battlePhase();
	Log("hang: game thread stuck for %d s at %s in %s%s%s%s; updates %ld, frame ends %ld; eax %08lx ebx %08lx ecx %08lx edx %08lx esi %08lx edi %08lx "
	    "ebp %08lx esp %08lx",
	    kStuckSeconds, at, game::Name(part), phase ? " (netplay: " : "", phase ? phase : "", phase ? ")" : "", updates, frameEnds, c.Eax, c.Ebx,
	    c.Ecx, c.Edx, c.Esi, c.Edi, c.Ebp, c.Esp);
	stack::ForEachCaller(s_copied, words, [](int offset, const char* name) { Log("hang:   [esp+%x] %s", offset, name); });
	FlushLog();
}

DWORD WINAPI Watch(void*) {
	const game::FrameBeat& beat = game::Frames();
	HANDLE gameThread = nullptr;
	long lastUpdate = -1, lastFrameEnd = -1;
	for (int still = 0;; Sleep(1000)) {
		const long updates = beat.updates, frameEnds = beat.frameEnds;
		const game::FramePart part = beat.part;
		// Moving: a new update began (or none runs now), or a frame ended. Before the first frame end only updates are
		// watched (the boot's loads take seconds).
		const bool updateMoved = updates != lastUpdate || part != game::FramePart::BattleUpdate;
		const bool frameMoved = frameEnds != lastFrameEnd || frameEnds == 0;
		lastUpdate = updates, lastFrameEnd = frameEnds;
		if ((updateMoved && frameMoved) || beat.thread == 0) {
			still = 0;
			continue;
		}
		if (++still != kStuckSeconds) continue;
		if (!gameThread) gameThread = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT, FALSE, beat.thread);
		if (!gameThread) continue;
		CONTEXT c{};
		const int words = Snapshot(gameThread, c);
		if (words >= 0) LogStall(c, words, part, updates, frameEnds);
	}
}

} // namespace

void Start(BattlePhaseName battlePhase) {
	s_battlePhase = battlePhase;
	CloseHandle(CreateThread(nullptr, 0, &Watch, nullptr, 0, nullptr));
}

} // namespace sfxt::hang
