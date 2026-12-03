#include "game/battle/SimFrame.hxx"

#include <xmmintrin.h>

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
	explicit SerialJobsScope(std::uint32_t* workers) : workers_(workers), outside_(workers ? *workers : 0) {
		if (workers_) *workers_ = 0;
	}
	~SerialJobsScope() {
		if (workers_) *workers_ = outside_;
	}
	SerialJobsScope(const SerialJobsScope&) = delete;
	SerialJobsScope& operator=(const SerialJobsScope&) = delete;

private:
	std::uint32_t* workers_;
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

} // namespace

SimFrame::SimFrame(const BattleAddresses& a, PadIo& pads, BattleSound& sound, HudResync& hud, BattleEffects& effects,
                   const void* image)
	: pads_(pads), sound_(sound), hud_(hud), effects_(effects),
	  seed_(reinterpret_cast<std::uint32_t*>(Resolve(a.rng.emRandomSingleton.va, image))),
	  workers_(a.jobs.scheduler.va ? reinterpret_cast<std::uint32_t*>(static_cast<std::uint8_t*>(Resolve(a.jobs.scheduler.va, image)) +
	                                                                  kSchedulerWorkers)
	                               : nullptr) {}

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
	hud_.SetReplaying(replaying);
}

int SimFrame::Run(BattleUpdate& update, const SimStep& step) {
	SetReplaying(step.pass != SimPass::Live);
	const FloatScope floats;
	const StreamScope stream(*seed_, stream_);
	const BattleSound::FrameScope sounds(sound_);
	sound_.BeginFrame({step.frame, step.fought});
	const BattleEffects::UpdateScope effects(effects_, static_cast<std::uint32_t>(step.frame), replaying_, step.rewindable);
	const PadIo::InjectScope pads(pads_, step.inputDirector, step.pads);
	const SerialJobsScope jobs(workers_);
	return update.RunOriginal(); // the scopes close in reverse order after it
}

} // namespace sfxt::game
