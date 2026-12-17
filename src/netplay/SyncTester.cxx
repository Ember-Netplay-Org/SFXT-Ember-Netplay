#include "SyncTester.hxx"

#include "ConfirmedPrompts.hxx"

#include <algorithm>
#include <limits>
#include <utility>

namespace sfxt::netplay {

namespace {

constexpr const char* kNoRegionDetail = "the hashes differ; the game names no region";

int ClampedDistance(int distance)
{
	return std::clamp(distance, 0, SyncTester::kMaxDistance);
}

} // namespace

SyncTester::SyncTester(BattleGame& game, const Config& config)
	: game_(game), config_(config), ringSize_(ClampedDistance(config.distance) + 1), schedule_(config.scheduleSeed),
	  ring_(static_cast<std::size_t>(ringSize_))
{
	config_.distance = ClampedDistance(config.distance);
	std::string why;
	// The ring's slots, one scratch slot for what a replay is compared as.
	if (!game_.PrepareSlots(ringSize_ + 1, &why)) {
		Fail(Verdict::GameFailure, -1, 0, why.empty() ? "the game refused the save slots" : why);
		return;
	}
	if (!SaveFrame(0)) return;
	ScheduleNextCheck();
}

// One frame, live or replayed, on the decision its gate's inputs make (ConfirmedPrompts.hxx): the intro's skip cannot
// differ between a first play and its re-simulation because both come through here.
// False when the frame's gate is not kept (reported).
bool SyncTester::Play(const FrameInputs& inputs, int frame, FramePass pass)
{
	const std::optional<ConfirmedPrompt> prompt = gates_.Decide(frame, inputs, game_.SkippableScene());
	if (!prompt) return Fail(Verdict::GateLost, frame, 0, "the frame's prompt gate is not kept");
	const BattleFrame played = BattleInputs(inputs, game_.InputsIgnored(), *prompt);
	if (pass == FramePass::Live && played.decisions.introSkip) {
		if (stats_.firstIntroSkip < 0) stats_.firstIntroSkip = frame;
		++stats_.introSkips;
	}
	game_.Advance(played, pass);
	return true;
}

bool SyncTester::Step(const FrameInputs& inputs)
{
	if (report_.verdict != Verdict::Clean) return false;
	At(frame_).inputs = inputs;
	if (!Play(inputs, frame_, FramePass::Live)) return false;
	++frame_;
	if (!SaveFrame(frame_)) return false; // also reports a failure the Advance latched
	if (frame_ < nextCheck_) return true;
	const int from = OldestRestorable(frame_, nextDepth_);
	ScheduleNextCheck();
	return from >= frame_ || Check(from, frame_);
}

void SyncTester::ScheduleNextCheck()
{
	if (config_.distance == 0) {
		nextCheck_ = std::numeric_limits<int>::max();
		return;
	}
	if (!schedule_) {
		nextCheck_ = frame_ + config_.distance;
		nextDepth_ = config_.distance;
		return;
	}
	nextCheck_ = frame_ + Random(1, config_.distance);
	nextDepth_ = Random(1, config_.distance);
}

// xorshift32: the schedule and nothing else draws from it.
int SyncTester::Random(int from, int to)
{
	schedule_ ^= schedule_ << 13;
	schedule_ ^= schedule_ >> 17;
	schedule_ ^= schedule_ << 5;
	return from + static_cast<int>(schedule_ % static_cast<std::uint32_t>(to - from + 1));
}

// Saves the state a frame starts from and records its hash and whether its frame
// reads inputs.
bool SyncTester::SaveFrame(int frame)
{
	if (!SaveTo(RingSlot(frame), frame, 0)) return false;
	Entry& entry = At(frame);
	entry.hash = game_.HashSlot(RingSlot(frame), HashScope::Local);
	entry.restorable = config_.inputsIgnoredToo ? game_.Loadable() : !game_.InputsIgnored();
	return true;
}

// One Save of the game, failing the test if the game refuses or has latched a reason.
bool SyncTester::SaveTo(int slot, int frame, int depth)
{
	return game_.Save(slot, frame) ? Healthy(frame, depth) : Refused(frame, depth, "the game refused a save");
}

// Back to the state saved at `frame`, failing the test on a refusal.
bool SyncTester::Restore(int frame, int depth)
{
	return game_.Load(RingSlot(frame)) ? Healthy(frame, depth) : Refused(frame, depth, "the game refused a load");
}

bool SyncTester::Healthy(int frame, int depth)
{
	return !game_.StateFailure() || Refused(frame, depth, "");
}

// Reports the game's latched reason, or `what` when it gave none. Always false.
bool SyncTester::Refused(int frame, int depth, const char* what)
{
	const char* why = game_.StateFailure();
	return Fail(Verdict::GameFailure, frame, depth, why ? why : what);
}

// The oldest frame within `depth` of `now` a rollback may start from: one that
// reads inputs. `now` itself when there is none (no check then).
int SyncTester::OldestRestorable(int now, int depth)
{
	int oldest = now;
	for (int frame = now - 1; frame >= std::max(0, now - depth); --frame) {
		if (At(frame).restorable) oldest = frame;
	}
	return oldest;
}

bool SyncTester::Check(int from, int now)
{
	const int depth = now - from;
	++stats_.checks;
	stats_.deepest = std::max(stats_.deepest, depth);
	++stats_.checksAt[static_cast<std::size_t>(depth)];
	if (config_.mispredict) {
		if (!Restore(from, depth)) return false;
		for (int frame = from; frame < now; ++frame) {
			const FrameInputs wrong = Perturbed(At(frame).inputs, frame, config_.perturbSeed);
			if (!Play(wrong, frame, FramePass::Check) || !Healthy(frame, depth)) return false;
		}
	}
	return CheckRestore(from, depth) && CheckReplay(from, now);
}

// Restores `from` and checks that it is what was saved.
bool SyncTester::CheckRestore(int from, int depth)
{
	if (!Restore(from, depth) || !SaveTo(ScratchSlot(), from, depth)) return false;
	++stats_.compared;
	const bool hashDiffers = game_.HashSlot(ScratchSlot(), HashScope::Local) != At(from).hash;
	if (!hashDiffers && !config_.compareImages) return true;
	std::string detail = Differences(RingSlot(from), ScratchSlot());
	if (!hashDiffers && detail.empty()) return true;
	return Fail(Verdict::RestoreMismatch, from, depth, detail.empty() ? kNoRegionDetail : std::move(detail));
}

// Replays from the restored state with the true inputs and compares each frame.
bool SyncTester::CheckReplay(int from, int now)
{
	const int depth = now - from;
	for (int frame = from; frame < now; ++frame) {
		if (!Play(At(frame).inputs, frame, FramePass::Check) || !SaveTo(ScratchSlot(), frame + 1, depth)) return false;
		++stats_.compared;
		if (game_.HashSlot(ScratchSlot(), HashScope::Local) == At(frame + 1).hash) continue;
		std::string detail = Differences(RingSlot(frame + 1), ScratchSlot());
		return Fail(Verdict::ReplayMismatch, frame + 1, depth, detail.empty() ? kNoRegionDetail : std::move(detail));
	}
	return true;
}

// The game's account of how the first-played image and the replayed one differ.
std::string SyncTester::Differences(int firstSlot, int otherSlot)
{
	game_.KeepImage(firstSlot, kSavedTag);
	game_.KeepImage(otherSlot, kReplayedTag);
	return game_.DescribeDifference(kSavedTag, kReplayedTag);
}

// Records the first failure only. Always returns false, so callers `return Fail(...)`.
bool SyncTester::Fail(Verdict verdict, int frame, int depth, std::string detail)
{
	if (report_.verdict == Verdict::Clean) report_ = Report{verdict, frame, depth, std::move(detail)};
	return false;
}

// Wrong inputs for the thrown-away timeline: every frame's pad differs from the
// true one, by bits the seed and the frame choose.
FrameInputs SyncTester::Perturbed(const FrameInputs& inputs, int frame, std::uint32_t seed)
{
	FrameInputs wrong = inputs;
	for (std::size_t machine = 0; machine < static_cast<std::size_t>(wrong.machines); ++machine) {
		std::uint32_t mix = seed ^ (static_cast<std::uint32_t>(frame) * 2654435761u) ^ ((machine + 1) * 0x9e3779b9u);
		mix ^= mix >> 15;
		mix *= 2246822519u;
		mix ^= mix >> 13;
		wrong.machine[machine].pad[0] ^= static_cast<std::uint16_t>((mix >> 8) | 1u);
		// A machine on the rematch prompt answers the other way: asked chooses, chosen lets go. The gates the stretch
		// plays decide on those words, and the replay on the true ones decides them again (PromptGates).
		if (wrong.machine[machine].prompt & rematch::Bits) wrong.machine[machine].prompt ^= rematch::ChoiceBit;
	}
	return wrong;
}

} // namespace sfxt::netplay
