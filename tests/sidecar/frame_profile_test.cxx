// HITCH: the battle frame's parts (net/FrameProfile.hxx). One tick is one millisecond here, so every figure is exact.
#include "net/FrameProfile.hxx"
#include "test_support.hxx"

#include <cmath>
#include <string>

using namespace sfxt::net;

namespace {

const int kSystem = 0, kOther = 0;
const void* const kSys = &kSystem;
const void* const kSys2 = &kOther;
const char kFight[] = ".?AVFight@Main@Flow@Battle@@";

bool Near(double a, double b) { return std::fabs(a - b) < 1e-9; }
double Part(const FrameSample& s, FramePart p) { return s.partMs[static_cast<size_t>(p)]; }

// An update with GGPO's poll running a rollback inside it, the live sim, then the overlay (a log line inside it),
// Present and the limiter, up to the next update.
FrameSample OneFrame(FrameProfile& p) {
	CHECK(!p.UpdateBegin(0, kSys)); // the System's first update: no frame before it
	p.Enter(FramePart::GgpoIdle, 10);
	p.Enter(FramePart::Load, 12);
	p.Leave(15);
	p.Enter(FramePart::Resim, 20);
	p.Resimulated();
	p.Leave(50);
	p.Leave(60);
	p.Enter(FramePart::Sim, 60);
	p.Leave(100);
	p.UpdateEnd(110, 1, 42, kFight);
	p.Enter(FramePart::Overlay, 120);
	p.Enter(FramePart::Log, 125);
	p.Leave(127);
	p.Leave(130);
	p.Enter(FramePart::Present, 130);
	p.Leave(140);
	p.Enter(FramePart::Limiter, 140);
	p.Leave(160);
	const std::optional<FrameSample> s = p.UpdateBegin(170, kSys);
	CHECK(s.has_value());
	return *s;
}

void PartsCountOnlyTheirOwnTime() {
	FrameProfile p(1);
	const FrameSample s = OneFrame(p);
	CHECK(Near(s.updateMs, 110));
	CHECK(Near(s.frameMs, 170));
	CHECK(Near(Part(s, FramePart::GgpoIdle), 50 - 3 - 30)); // 10..60 less the load and the resim inside it
	CHECK(Near(Part(s, FramePart::Load), 3));
	CHECK(Near(Part(s, FramePart::Resim), 30));
	CHECK(Near(Part(s, FramePart::Sim), 40));
	CHECK(Near(s.updateRestMs, 110 - 17 - 3 - 30 - 40));
	CHECK(Near(Part(s, FramePart::Overlay), 8));
	CHECK(Near(Part(s, FramePart::Log), 2));
	CHECK(Near(Part(s, FramePart::Present), 10));
	CHECK(Near(Part(s, FramePart::Limiter), 20));
	CHECK(Near(s.betweenRestMs, 60 - 8 - 2 - 10 - 20));
	CHECK_EQ(s.resimFrames, 1);
	CHECK_EQ(s.battle, 1);
	CHECK_EQ(s.frame, 42);
	CHECK_EQ(s.update, 1);
	CHECK_EQ(std::string(s.scene), std::string(kFight));
	CHECK_EQ(std::string(s.Mostly().first), std::string("sim"));
}

void TheNextFrameStartsClean() {
	FrameProfile p(1);
	OneFrame(p);
	p.Enter(FramePart::Sound, 175);
	p.Leave(176);
	p.UpdateEnd(180, 0, -1, nullptr);
	const std::optional<FrameSample> s = p.UpdateBegin(200, kSys);
	CHECK(s.has_value());
	CHECK(Near(s->updateMs, 10));
	CHECK(Near(s->frameMs, 30));
	CHECK(Near(Part(*s, FramePart::Sound), 1));
	CHECK(Near(Part(*s, FramePart::Sim), 0));
	CHECK_EQ(s->resimFrames, 0);
	CHECK_EQ(s->update, 2);
	CHECK(s->scene == nullptr);
	CHECK_EQ(ShortClassName(s->scene), std::string("-"));
}

void ANewSystemOrAnUnfinishedUpdateGivesNoFrame() {
	FrameProfile p(1);
	CHECK(!p.UpdateBegin(0, kSys));
	p.UpdateEnd(10, 0, -1, nullptr);
	CHECK(!p.UpdateBegin(5000, kSys2)); // another battle: the gap is its loading, not a frame
	CHECK(!p.UpdateBegin(5020, kSys2)); // the update before never ended
	p.UpdateEnd(5030, 0, -1, nullptr);
	const std::optional<FrameSample> s = p.UpdateBegin(5040, kSys2);
	CHECK(s.has_value());
	CHECK_EQ(s->update, 2);
	CHECK(Near(s->frameMs, 20));
}

// A part still open where the update ends (or starts) splits there: each side gets the time it ran on that side.
void APartOpenAcrossTheEdgeSplits() {
	FrameProfile p(1);
	CHECK(!p.UpdateBegin(0, kSys));
	p.Enter(FramePart::Link, 90);
	p.Enter(FramePart::Log, 95);
	p.UpdateEnd(100, 0, -1, nullptr);
	p.Leave(104); // the log line: 5 ms inside, 4 between
	p.Leave(110); // the link: 5 inside, 6 between
	const std::optional<FrameSample> s = p.UpdateBegin(120, kSys);
	CHECK(s.has_value());
	CHECK(Near(Part(*s, FramePart::Log), 9));
	CHECK(Near(Part(*s, FramePart::Link), 11));
	CHECK(Near(s->updateRestMs, 100 - 10));
	CHECK(Near(s->betweenRestMs, 20 - 10));
}

void DeepNestingStaysBalanced() {
	FrameProfile p(1);
	CHECK(!p.UpdateBegin(0, kSys));
	for (int i = 0; i < 20; ++i) p.Enter(FramePart::Sim, i);
	for (int i = 0; i < 20; ++i) p.Leave(40 + i);
	p.Enter(FramePart::Sound, 70);
	p.Leave(75);
	p.UpdateEnd(80, 0, -1, nullptr);
	const std::optional<FrameSample> s = p.UpdateBegin(90, kSys);
	CHECK(s.has_value());
	CHECK(Near(Part(*s, FramePart::Sim), 59)); // the outermost from 0 to 59, inner ones its own
	CHECK(Near(Part(*s, FramePart::Sound), 5));
	p.Leave(95); // one Leave too many is ignored
}

void SlowIsEitherTheUpdateOrTheFrame() {
	FrameSample s;
	s.updateMs = 10;
	s.frameMs = 16.7;
	CHECK(!IsHitch(s, 50));
	s.frameMs = 50;
	CHECK(IsHitch(s, 50));
	s.frameMs = 20;
	s.updateMs = 60;
	CHECK(IsHitch(s, 50));
	CHECK(!IsHitch(s, 0)); // 0: off
}

void ThresholdFromTheEnvironment() {
	CHECK(Near(HitchThresholdMs(nullptr), 50));
	CHECK(Near(HitchThresholdMs(""), 50));
	CHECK(Near(HitchThresholdMs("20"), 20));
	CHECK(Near(HitchThresholdMs("7.5"), 7.5));
	CHECK(Near(HitchThresholdMs("0"), 0));
	CHECK(Near(HitchThresholdMs("-3"), 50));
	CHECK(Near(HitchThresholdMs("fast"), 50));
}

void ClassNamesAreShortened() {
	CHECK_EQ(ShortClassName(kFight), std::string("Fight@Main@Flow@Battle"));
	CHECK_EQ(ShortClassName(".?AUState@@"), std::string("State"));
	CHECK_EQ(ShortClassName("Plain"), std::string("Plain"));
	CHECK_EQ(ShortClassName(nullptr), std::string("-"));
	CHECK_EQ(ShortClassName(""), std::string("-"));
}

void TheLineNamesEveryPart() {
	FrameProfile p(1);
	const std::string line = HitchLine(OneFrame(p), 0);
	CHECK_EQ(line.rfind("hitch: battle 1 frame 42 update 1 scene Fight@Main@Flow@Battle: update 110.0 ms, frame 170.0 ms, mostly sim 40.0 ms; update:", 0),
	         size_t{0});
	CHECK(line.find(" sim 40.0 resim 30.0 (1 frames) save 0.0 load 3.0 ggpo-idle 17.0 ggpo-input 0.0 sound 0.0 link 0.0 log 2.0 dump 0.0 rest 20.0;") !=
	      std::string::npos);
	CHECK(line.find("; between: overlay 8.0 present 10.0 limiter 20.0 rest 20.0") != std::string::npos);
	CHECK(line.find("not logged") == std::string::npos);
	CHECK(HitchLine(FrameSample{}, 3).find("; 3 more slow frames not logged") != std::string::npos);
}

void MostlyTakesTheRestsToo() {
	FrameSample s;
	s.partMs[static_cast<size_t>(FramePart::Present)] = 30;
	s.betweenRestMs = 400;
	CHECK_EQ(std::string(s.Mostly().first), std::string("between-rest"));
	s.updateRestMs = 500;
	CHECK_EQ(std::string(s.Mostly().first), std::string("update-rest"));
}

void TheGateLetsABurstThenOneEveryPeriod() {
	HitchGate gate(1000);
	for (int i = 0; i < HitchGate::kBurst; ++i) CHECK(gate.Allow(i));
	CHECK(!gate.Allow(100));
	CHECK(!gate.Allow(500));
	CHECK(gate.Allow(HitchGate::kBurst - 1 + 1000));
	CHECK_EQ(gate.TakeSkipped(), 2);
	CHECK_EQ(gate.TakeSkipped(), 0);
	CHECK(!gate.Allow(1500));
	gate.Reset(); // a new battle System: a new burst
	CHECK(gate.Allow(1501));
	CHECK_EQ(gate.TakeSkipped(), 0);
}

void TheStatsSumAWindowAndNameTheRollbackCost() {
	FrameStats stats;
	CHECK(stats.Empty());
	FrameSample plain;
	plain.battle = 1;
	plain.updateMs = 4;
	plain.frameMs = 16.7;
	plain.partMs[static_cast<size_t>(FramePart::Sim)] = 3;
	FrameSample rolled = plain;
	rolled.updateMs = 20;
	rolled.frameMs = 26; // a late frame
	rolled.resimFrames = 4;
	rolled.partMs[static_cast<size_t>(FramePart::Resim)] = 8; // 2 ms per replayed frame
	rolled.partMs[static_cast<size_t>(FramePart::Load)] = 1;
	for (int i = 0; i < FrameStats::kWindowFrames - 1; ++i) stats.Add(plain);
	CHECK(!stats.Due());
	stats.Add(rolled);
	CHECK(stats.Due());
	const std::string line = stats.Line();
	CHECK(line.find("battle 1 frames 600 (1 rolled back, 4 frames replayed)") != std::string::npos);
	CHECK(line.find("over 16.7 ms 1, over 33.3 ms 0") != std::string::npos);
	CHECK(line.find("resim 2.00 ms per replayed frame, load 1.00 ms") != std::string::npos);
	CHECK(line.find("late over 20 ms 1, over 25 ms 1") != std::string::npos);
	CHECK(line.find("limiter") != std::string::npos);
	CHECK(FrameStats{}.Line().find("rollback frames") == std::string::npos); // nothing rolled back: no such part
}

} // namespace

int main() {
	PartsCountOnlyTheirOwnTime();
	TheNextFrameStartsClean();
	ANewSystemOrAnUnfinishedUpdateGivesNoFrame();
	APartOpenAcrossTheEdgeSplits();
	DeepNestingStaysBalanced();
	SlowIsEitherTheUpdateOrTheFrame();
	ThresholdFromTheEnvironment();
	ClassNamesAreShortened();
	TheLineNamesEveryPart();
	MostlyTakesTheRestsToo();
	TheGateLetsABurstThenOneEveryPeriod();
	TheStatsSumAWindowAndNameTheRollbackCost();
	std::puts("SfxtFrameProfile: ok");
	return 0;
}
