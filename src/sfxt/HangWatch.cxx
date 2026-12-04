// The hang watchdog (HangWatch.hxx).
#include "HangWatch.hxx"

#include <windows.h>

#include <algorithm>
#include <cstring>

#include "Sfxt.hxx"
#include "game/BattleDriver.hxx"
#include "game/FramePart.hxx"
#include "game/ModulePlace.hxx"

namespace sfxt::hang {

namespace {

constexpr int kStuckSeconds = 5;
constexpr int kStackWords = 2048; // the stack copied, from esp
constexpr int kCallersShown = 24;

BattlePhaseName s_battlePhase;
DWORD s_copied[kStackWords]; // only the watchdog's thread uses it

// The game thread's registers and a copy of its stack while it is suspended: nothing that takes a lock (the log's queue,
// the heap, the loader's) the game thread may hold. The lines come after it runs again. Words copied, or -1.
int Snapshot(HANDLE thread, CONTEXT& c) {
	c.ContextFlags = CONTEXT_FULL;
	if (SuspendThread(thread) == static_cast<DWORD>(-1)) return -1;
	int words = -1;
	if (GetThreadContext(thread, &c)) {
		words = 0;
		MEMORY_BASIC_INFORMATION region{};
		const auto* stack = reinterpret_cast<const DWORD*>(c.Esp);
		if (VirtualQuery(stack, &region, sizeof region)) {
			const auto* end = reinterpret_cast<const DWORD*>(static_cast<const BYTE*>(region.BaseAddress) + region.RegionSize);
			words = static_cast<int>((std::min)(static_cast<ptrdiff_t>(kStackWords), end - stack));
			std::memcpy(s_copied, stack, static_cast<std::size_t>(words) * sizeof(DWORD));
		}
	}
	ResumeThread(thread);
	return words;
}

void LogStall(const CONTEXT& c, int words, game::FramePart part, long updates, long frameEnds) {
	char at[160];
	game::Where(c.Eip, at, sizeof at);
	const char* phase = s_battlePhase ? s_battlePhase() : nullptr;
	Log("hang: game thread stuck for %d s at %s in %s%s%s%s; updates %ld, frame ends %ld; eax %08lx ebx %08lx ecx %08lx edx %08lx esi %08lx edi %08lx "
	    "ebp %08lx esp %08lx",
	    kStuckSeconds, at, game::Name(part), phase ? " (netplay: " : "", phase ? phase : "", phase ? ")" : "", updates, frameEnds, c.Eax, c.Ebx,
	    c.Ecx, c.Edx, c.Esi, c.Edi, c.Ebp, c.Esp);
	for (int i = 0, shown = 0; i < words && shown < kCallersShown; ++i) {
		MEMORY_BASIC_INFORMATION code{};
		if (!VirtualQuery(reinterpret_cast<void*>(s_copied[i]), &code, sizeof code) ||
		    !(code.Protect & (PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE)))
			continue;
		game::Where(s_copied[i], at, sizeof at);
		Log("hang:   [esp+%x] %s", i * 4, at);
		++shown;
	}
	FlushLog();
}

DWORD WINAPI Watch(void*) {
	const game::UpdateBeat& updates = game::Beat();
	const game::FrameBeat& frames = game::Frames();
	HANDLE gameThread = nullptr;
	long lastUpdate = -1, lastFrameEnd = -1;
	for (int still = 0;; Sleep(1000)) {
		const long update = updates.begun, frameEnd = frames.frameEnds;
		// Moving: a new update began (or none runs now), or a frame ended. Before the first frame end nothing is watched
		// but updates (the boot's loads take seconds).
		const bool updateMoved = update != lastUpdate || !updates.inside;
		const bool frameMoved = frameEnd != lastFrameEnd || frameEnd == 0;
		lastUpdate = update, lastFrameEnd = frameEnd;
		const unsigned long thread = frames.thread ? frames.thread.load() : updates.thread.load();
		if ((updateMoved && frameMoved) || thread == 0) {
			still = 0;
			continue;
		}
		if (++still != kStuckSeconds) continue;
		if (!gameThread) gameThread = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT, FALSE, thread);
		if (!gameThread) continue;
		const game::FramePart part = frames.part;
		CONTEXT c{};
		const int words = Snapshot(gameThread, c);
		if (words >= 0) LogStall(c, words, part, update, frameEnd);
	}
}

} // namespace

void Start(BattlePhaseName battlePhase) {
	s_battlePhase = battlePhase;
	CloseHandle(CreateThread(nullptr, 0, &Watch, nullptr, 0, nullptr));
}

} // namespace sfxt::hang
