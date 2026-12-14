#pragma once

#include "ember/ReplayInputs.hxx"
#include "common/ReplayTransport.hxx"
#include "netplay/SessionSeat.hxx"

#include <algorithm>
#include <optional>

namespace sfxte {

// One clock for the recording, the strip and the input lanes. All calls run on the game thread.
// Backward seeks restore a retained fight state first. Both directions then play recorded inputs
// in bounded batches, stopping exactly at the requested frame.
class ReplayControls final : public sfxt::netplay::ReplayDriver, private sf4e::takeover::Port {
	using Command = sf4e::replaytransport::Command;
	using Phase = sf4e::takeover::Phase;
	using Machine = sf4e::takeover::Machine;
public:
	void Start(std::uint32_t id, int frames, sf4e::replaytransport::Offer offer, bool meter)
	{
		*this = ReplayControls{};
		view_.playback = true;
		view_.session = id;
		view_.offer = offer;
		view_.offer.layout = sf4e::replaytransport::Layout::Menu;
		view_.meter = meter;
		view_.seek.total = view_.roundFrames[0] = static_cast<std::uint32_t>(frames);
		view_.seek.last = view_.seek.total - 1;
	}

	const sf4e::replaytransport::View& View() const { return view_; }
	bool Menu() const { return menu_; }
	bool Paused() const { return clock_.Paused(); }
	bool CanTakeover() const { return view_.offer.takeover && !seek_.Seeking() && (take_.Taken() || fight_); }
	bool FollowingFile() const override { return !take_.Taken() || seek_.Seeking(); }
	void Facing(bool p1FacesLeft) { p1FacesLeft_ = p1FacesLeft; }
	std::optional<int> TakeRestore() {
		if (!seek_.TakeRestore()) return std::nullopt;
		return seek_.Target();
	}
	bool SeekStalled(int frame) { return !menu_ && !seek_.Progress(frame); }
	enum class RestoreKind { Seek, Practice };
	RestoreKind CancelRestore() {
		seek_.Cancel();
		seek_.ClearLoop();
		clock_.Pause();
		++view_.refused;
		const auto kind = restoreKind_;
		restoreKind_ = RestoreKind::Seek;
		return kind;
	}
	bool Verifiable() const { return !take_.Taken() && !seek_.Seeking(); }

	void Publish(int position, bool armed, int round = 0)
	{
		view_.armed = armed;
		view_.round = round;
		view_.cursor = view_.seek.position = static_cast<std::uint32_t>(position);
		view_.paused = menu_ || clock_.Paused();
		view_.divisor = clock_.Divisor();
		view_.takeover = take_.GetPhase();
		view_.plan = take_.GetPlan();
		seek_.Show(view_.seek);
	}

	// Opening the menu suspends cadence, not the user's pause/speed settings.
	void ToggleMenu()
	{
		if (!view_.armed) return;
		menu_ = !menu_;
		++view_.taken;
	}

	// A click lands paused so the selected frame remains visible after the menu closes.
	void SeekTo(int target)
	{
		if (!menu_ || !view_.offer.seek || take_.Taken()) return;
		const int cursor = static_cast<int>(view_.cursor);
		const auto order = seek_.To(target, cursor, Bounds());
		clock_.Pause();
		if (order.made) BeginSeek(order.target, cursor);
		ToggleMenu();
	}

	void Apply(Command command, sf4e::replaytransport::Device device)
	{
		using namespace sf4e::replaytransport;
		if (!view_.armed) return;
		view_.device = device;
		++view_.taken;
		const int position = static_cast<int>(view_.cursor);
		switch (KindOf(command)) {
		case Kind::Transport:
			if (!take_.Taken()) {
				if (menu_ && command == Command::Step) clock_.Pause();
				clock_.Apply(command);
			}
			break;
		case Kind::Layer:
			if (command == Command::Inputs) view_.lanes = !view_.lanes;
			else view_.meter = !view_.meter;
			break;
		case Kind::Seek:
			if (view_.offer.seek && !take_.Taken()) {
				const auto order = seek_.Plan(command, position, Bounds());
				if (order.pause) clock_.Pause();
				if (order.made) BeginSeek(order.target, position);
			}
			break;
		case Kind::Takeover:
			if (!view_.offer.takeover || seek_.Seeking()) break;
			if (take_.Act(StepOf(command, take_.GetPhase()), *this) == Machine::Acted::Refused) ++view_.refused;
			break;
		}
	}

	// A new per-game file must be open before the rematch advances.
	void HoldForEncoder(bool hold) { encoderHold_ = hold; }
	int Frames(int cursor, bool fight) override
	{
		fight_ = fight;
		if (menu_ || encoderHold_) return 0;
		if (seek_.Reached(cursor)) seek_.Land();
		if (!clock_.Paused()) {
			const auto wrap = seek_.Wrap(cursor);
			if (wrap.made) BeginSeek(wrap.target, cursor);
		}
		if (seek_.Seeking()) {
			// Negative distance waits for the game thread to restore a retained state.
			return std::clamp(seek_.Target() - cursor, 0, static_cast<int>(sf4e::replaytransport::kMostSeekFrames));
		}
		if (take_.Taken()) {
			take_.EndRound(fight && cursor < static_cast<int>(view_.seek.total), *this);
			return take_.GetPhase() == Phase::Playing ? 1 : 0;
		}
		return clock_.Hold() ? 0 : 1;
	}

	void ObserveInput(int frame) override
	{
		const auto at = static_cast<std::uint32_t>(frame);
		history_.Played(at);
		// Round reset discards the previous fight's native saves. A
		// loop belongs to that fight, just like the Restart and Jump Back floor.
		if (seek_.Loop() != sf4e::replaytransport::LoopPhase::Off &&
		    static_cast<int>(history_.First(at + 1)) > seek_.MarkA()) seek_.ClearLoop();
	}
	std::uint32_t FirstInput() const { return history_.First(view_.cursor); }

	void Drive(sfxt::netplay::FrameRecord& record, const sfxt::netplay::SfxtInput& local) const override
	{
		if (FollowingFile()) return;
		const auto& plan = take_.GetPlan();
		auto& inputs = record.inputs.machine;
		inputs[plan.side].pad[0] = local.pad[0];
		auto& other = inputs[1 - plan.side].pad[0];
		const bool otherOnRight = (plan.side == 0) != p1FacesLeft_;
		namespace bits = sf4e::replayinputs;
		other = static_cast<std::uint16_t>(sf4e::takeover::OtherWord(plan.other, other, otherOnRight, {bits::Left, bits::Right, bits::Down}));
		record.decisions = {};
	}

private:
	void BeginSeek(int target, int position, RestoreKind kind = RestoreKind::Seek) {
		restoreKind_ = kind;
		seek_.Begin(target, position);
	}
	sf4e::replaytransport::SeekBounds Bounds() const {
		const auto first = FirstInput();
		return {first < view_.cursor ? static_cast<int>(first) : 0, static_cast<int>(view_.seek.last)};
	}
	bool Keep(int) override
	{
		if (!fight_ || view_.cursor >= view_.seek.total) return false;
		anchor_ = static_cast<int>(view_.cursor);
		seek_.ClearLoop();
		return true;
	}
	bool PutBack() override
	{
		const auto cursor = static_cast<int>(view_.cursor);
		if (cursor != anchor_) BeginSeek(anchor_, cursor, RestoreKind::Practice);
		return true;
	}
	void Entered(Phase phase) override
	{
		if (phase == Phase::Off) clock_.Pause();
		else clock_.Reset();
	}

	replays::FightHistory history_;
	sf4e::replaytransport::View view_;
	sf4e::replaytransport::Transport clock_;
	sf4e::replaytransport::Seek seek_;
	Machine take_;
	int anchor_ = 0;
	RestoreKind restoreKind_ = RestoreKind::Seek;
	bool menu_ = false, fight_ = false, p1FacesLeft_ = false;
	bool encoderHold_ = false;
};

} // namespace sfxte
