#include "game/battle/SimFrame.hxx"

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

const SimFrame* SimFrame::s_running = nullptr;

SimFrame::SimFrame(const BattleAddresses& a, PadIo& pads, BattleSound& sound, BattleEffects& effects, const void* image)
	: pads_(pads), sound_(sound), effects_(effects),
	  seed_(reinterpret_cast<std::uint32_t*>(Resolve(a.rng.emRandomSingleton.va, image))) {}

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

bool SimFrame::Replaying() {
	return s_running && s_running->replaying_;
}

int SimFrame::Run(BattleUpdate& update, const SimStep& step) {
	assert(!s_running && "SimFrame: one frame at a time");
	SetReplaying(step.pass != SimPass::Live);
	s_running = this;
	int result;
	{
		const FloatScope floats;
		const StreamScope stream(*seed_, stream_);
		const BattleSound::FrameScope sounds(sound_);
		sound_.BeginFrame({step.frame, step.fought});
		const BattleEffects::UpdateScope effects(effects_, static_cast<std::uint32_t>(step.frame));
		const PadIo::InjectScope pads(pads_, step.inputDirector, step.pads);
		result = update.RunOriginal();
	}
	s_running = nullptr;
	return result;
}

} // namespace sfxt::game
