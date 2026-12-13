#include "game/battle/SimFrame.hxx"
#include "game/TrainingPads.hxx"

#include <xmmintrin.h>

#include <cassert>

namespace sfxt::game {
namespace {

constexpr unsigned short kSimFpuControl = 0x027F; // x87: 53-bit precision, round to nearest, every exception masked
constexpr unsigned kSimMxcsr = 0x1F80;            // SSE: round to nearest, every exception masked, no FTZ or DAZ

// R16: the frame's floating point state in, the outside one back after, whatever the frame's code did to it.
class FloatScope {
public:
	FloatScope() : mxcsr_(_mm_getcsr()) {
		unsigned short outside = 0;
		unsigned short sim = kSimFpuControl;
		__asm fnstcw outside
		__asm fldcw sim
		control_ = outside;
		_mm_setcsr(kSimMxcsr);
	}
	~FloatScope() {
		_mm_setcsr(mxcsr_);
		unsigned short outside = control_;
		__asm fldcw outside
	}
	FloatScope(const FloatScope&) = delete;
	FloatScope& operator=(const FloatScope&) = delete;

private:
	unsigned mxcsr_;
	unsigned short control_ = 0;
};

// R17: the EmRandom singleton draws the sim stream for the frame; the outside stream goes on where it was.
// The battle's job lists on the calling thread for one update (the scheduler's worker switch cleared, then put back).
constexpr std::size_t kSchedulerWorkers = 0x40;
class SerialJobsScope {
public:
	explicit SerialJobsScope(std::uint32_t& workers) : workers_(workers), outside_(workers) { workers_ = 0; }
	~SerialJobsScope() { workers_ = outside_; }
	SerialJobsScope(const SerialJobsScope&) = delete;
	SerialJobsScope& operator=(const SerialJobsScope&) = delete;

private:
	std::uint32_t& workers_;
	std::uint32_t outside_;
};

class StreamScope {
public:
	StreamScope(std::uint32_t& seed, std::uint32_t& stream) : seed_(seed), stream_(stream), outside_(seed) { seed_ = stream_; }
	~StreamScope() {
		stream_ = seed_;
		seed_ = outside_;
	}
	StreamScope(const StreamScope&) = delete;
	StreamScope& operator=(const StreamScope&) = delete;

private:
	std::uint32_t& seed_;
	std::uint32_t& stream_;
	std::uint32_t outside_;
};

// Both builds: EDI = movie wrapper, ECX = 0, stack = force (false, consume only a pending tick).
__declspec(naked) void __fastcall ConsumeAnnouncement(void* /*movie*/, void* /*advance*/) {
	__asm {
		push ebx
		push esi
		push edi
		mov edi, ecx
		xor ecx, ecx
		push 0
		call edx
		pop edi
		pop esi
		pop ebx
		ret
	}
}

} // namespace

SimFrame::SimFrame(const BattleAddresses& a, PadIo& pads, BattleSound& sound, BattleEffects& effects, const void* image)
	: pads_(pads), sound_(sound), effects_(effects),
	  announceMovie_(a.hud.announceMovie.Present() && a.hud.advanceAnnounce.Present()
	                     ? reinterpret_cast<void* const*>(Resolve(a.hud.announceMovie.va, image)) : nullptr),
	  advanceAnnounce_(announceMovie_ ? Resolve(a.hud.advanceAnnounce.va, image) : nullptr),
	  seed_(reinterpret_cast<std::uint32_t*>(Resolve(a.rng.emRandomSingleton.va, image))),
	  workers_(*reinterpret_cast<std::uint32_t*>(static_cast<std::uint8_t*>(Resolve(a.jobs.scheduler.va, image)) + kSchedulerWorkers)) {
	assert(a.jobs.scheduler.va && "SimFrame: the build table names the job scheduler (BattleStack refuses one without)");
}

void SimFrame::AdvanceAnnouncement() {
	// No global movie pass: menus and other application UI still tick once per draw.
	if (!announceMovie_) return;
	void* movie = *announceMovie_;
	if (!movie) return;
	sound_.SetReplaying(true); // ignore PlaySound calls from the frames the viewer skips
	ConsumeAnnouncement(movie, advanceAnnounce_);
	sound_.SetReplaying(replaying_);
}

void SimFrame::StartBattle(std::uint32_t seed) {
	stream_ = seed;
	SetReplaying(false);
}

void SimFrame::Rewound() {
	SetReplaying(true);
}

void SimFrame::SetReplaying(bool replaying) {
	replaying_ = replaying;
	sound_.SetReplaying(replaying);
}

int SimFrame::Run(BattleUpdate& update, const SimStep& step) {
	SetReplaying(step.pass != SimPass::Live);
	const FloatScope floats;
	const StreamScope stream(*seed_, stream_);
	const BattleSound::FrameScope sounds(sound_);
	sound_.BeginFrame({step.frame, step.fought});
	const BattleEffects::UpdateScope effects(effects_, static_cast<std::uint32_t>(step.frame), replaying_, step.rewindable);
	const SerialJobsScope jobs(workers_);
	if (step.replay) {
		const ReplayFeed::Scope watch(*step.replay);
		return update.RunOriginal(); // Replay::Director, not the netplay injector, owns the input queue
	}
	const PadIo::InjectScope pads(pads_, step.inputDirector, step.pads);
	return update.RunOriginal();
}

} // namespace sfxt::game
