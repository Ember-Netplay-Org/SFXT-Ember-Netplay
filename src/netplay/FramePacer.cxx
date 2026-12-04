#include "FramePacer.hxx"

#include <cmath>
#include <optional>

namespace sfxt::netplay {

namespace {

int Microseconds(double ms)
{
	return static_cast<int>(std::lround(ms * 1000.0));
}

} // namespace

FramePacer::FramePacer()
{
	controller_.InitDefaults();
	controller_.continuous = true;
	Tune(PaceTuning{});
}

void FramePacer::Tune(const PaceTuning& tuning)
{
	controller_.riftDeadZoneFrames = tuning.deadZoneFrames;
	controller_.riftGain = tuning.gain;
	controller_.riftSmoothing = tuning.smoothing;
}

void FramePacer::Reset()
{
	controller_.Reset();
	mailbox_.Reset();
}

void FramePacer::Sample(const RollbackSession& session)
{
	PaceSample sample;
	if (session.LinkState().stalled) {
		sample.kind = PaceSample::Kind::Stalled;
	} else if (const std::optional<RollbackSession::Rift> rift = session.Running() ? session.ReadRift() : std::nullopt) {
		sample.kind = PaceSample::Kind::Measured;
		sample.rift = *rift;
	}
	Sample(sample);
}

void FramePacer::Sample(const PaceSample& sample)
{
	// What the frames since the last sample really changed, signed: the debt
	// moves by exactly that much, whichever way the target has turned since.
	controller_.OnShiftApplied(mailbox_.TakeApplied() / 1000.0);
	double requestMs = 0.0;
	switch (sample.kind) {
	case PaceSample::Kind::Gated:
		break;
	case PaceSample::Kind::Stalled:
		// A stalled frame already gives the other machine time, and its reading
		// is off by several frames: hold the average, drop the debt.
		controller_.OnPredictionStall();
		break;
	case PaceSample::Kind::Measured:
		controller_.OnRiftSample(sample.rift.localFramesBehind, sample.rift.remoteFramesBehind);
		requestMs = controller_.NextShiftMs();
		break;
	}
	mailbox_.Request(Microseconds(requestMs));
}

double FramePacer::LimiterPeriodMs(double periodMs, double elapsedMs)
{
	taken_ = mailbox_.Take();
	if (taken_.requestUs == 0) return periodMs;
	return sf4e::pacing::ShiftedPeriodMs(periodMs, elapsedMs, taken_.requestUs / 1000.0);
}

void FramePacer::LimiterDone(double periodMs, double frameMs)
{
	if (taken_.requestUs == 0) return;
	const double appliedMs = sf4e::pacing::AppliedShiftMs(periodMs, frameMs, taken_.requestUs / 1000.0);
	// Dropped by the mailbox when a Reset came between the Take and now.
	mailbox_.Complete(taken_.generation, Microseconds(appliedMs));
	taken_ = {};
}

} // namespace sfxt::netplay
