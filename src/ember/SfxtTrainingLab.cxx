// Ember's Training lab over SFxT's Training battle (SfxtTrainingLab.hxx).
#include "ember/SfxtTrainingLab.hxx"

#include "ember/SfxtPickStore.hxx"
#include "ember/SfxtTraining.hxx"
#include "sfxt/Sfxt.hxx"

#include "training/LabCore.hxx"
#include "training/RecordingBank.hxx"

#include <atomic>
#include <deque>
#include <utility>

namespace sfxte {

namespace {

namespace training = sf4e::training;
namespace game = sfxt::game;
using training::Action;
using training::Mode;

// SFxT's pad word and the lab's: the same bits (directions 1 to 8, LP 0x10, MP 0x20, LK 0x40, MK 0x80, HK 0x800) but
// HP, which is SFxT's 0x200 and the lab's 0x400 (training::FightButtons): the two swapped, every other bit kept, so no
// bit is lost either way (SFV's word is laid out alike: SfvLabInput.hxx).
constexpr unsigned kSfxtHp = 0x200, kLabHp = 0x400;
constexpr unsigned SwapHp(unsigned word) {
	return (word & ~(kSfxtHp | kLabHp)) | ((word & kSfxtHp) ? kLabHp : 0) | ((word & kLabHp) ? kSfxtHp : 0);
}
static_assert(SwapHp(SwapHp(0xFFFF)) == 0xFFFF && SwapHp(0x200) == 0x400, "HP's bit swaps both ways");
// The player's Start and Select stay theirs while the lab writes their word: the pause menu, Training's own reset.
constexpr unsigned kMenuButtons = 0x4000 | 0x8000;

// What outlives a battle. The dummy teams' slots, kept between battles (by the dummy's point), and the reply's plan and
// draws: game thread only. The channel where the controls meet the game thread, and whether they are open: any thread.
training::RecordingBanks s_banks;
training::ReplyLab s_replies;
training::LabChannel s_channel;
std::atomic<bool> s_controlsOpen{false};

} // namespace

training::View ReadTrainingLab() {
	return s_channel.Read();
}

bool SubmitTrainingLab(const training::Command& command) {
	return s_channel.Submit(command);
}

void SetTrainingLabControlsOpen(bool open) {
	s_controlsOpen = open;
}

TrainingLab::TrainingLab(std::uint64_t battle) : battle_(battle) {}

TrainingLab::~TrainingLab() {
	Close(false);
}

void TrainingLab::Leave() {
	Close(live_ != nullptr);
}

void TrainingLab::Publish(const training::MeterView* meter) {
	const TrainingView battle = ReadTrainingView();
	s_channel.Publish([&](training::View& view) {
		view = session_.GetView();
		if (meter) view.meter = *meter;
		view.leavingIn = battle.leavingIn;
		view.leavingCall = battle.leavingCall;
		view.acks = acks_;
		view.exportId = exportId_;
		view.exportedSlot = exportedSlot_;
		view.exported = exported_;
	});
}

// The dummy's two player records (its point's and its partner's, often one record).
bool TrainingLab::WriteDummy(const game::PlayerControl& point, const game::PlayerControl& partner) {
	return game::WriteControl(live_, slots_->dummy[0], point) && game::WriteControl(live_, slots_->dummy[1], partner);
}

void TrainingLab::GiveBack() {
	if (live_ && slots_ && WriteDummy(kept_[0], kept_[1]))
		sfxt::Log("training lab: the dummy's control back to kind %d device %d", kept_[0].kind, kept_[0].device);
	else sfxt::Log("training lab: the dummy's control could not be given back (the battle has gone)");
}

void TrainingLab::Open() {
	state_ = State::Open;
	// The dummy's slots from the last battle with this dummy (Training select's: the game's own select is never shown).
	const int fighter = CurrentPick(Whose::Dummy).team.point.id;
	const bool kept = s_banks.Holds(fighter);
	session_.Enter(s_banks.Attach(fighter));
	s_replies.Close();
	s_replies.Seed(session_);
	const std::optional<game::PlayerControl> control = game::ReadControl(live_, slots_->dummy[0]);
	sfxt::Log("training lab: battle %llu, the dummy's slots %s; pad words: player %d, dummy %d and %d; the dummy's control kind %d "
			  "device %d, action %d",
		static_cast<unsigned long long>(battle_), kept ? "kept from its last battle" : "empty", slots_->player, slots_->dummy[0],
		slots_->dummy[1], control ? control->kind : -9, control ? control->device : -9, game::ReadDummyAction(live_));
	Publish(nullptr);
}

// `live`: the battle still updates (its control goes back). Once: a lab closed stays closed for its battle.
void TrainingLab::Close(bool live) {
	if (state_ != State::Open) return;
	state_ = State::Closed;
	if (control_.Release() && live) GiveBack();
	s_banks.Detach(session_.TakeBank());
	s_replies.Close();
	sfxt::Log("training lab: battle %llu closed", static_cast<unsigned long long>(battle_));
	s_channel.Close(training::Session{}.GetView());
}

// One command from the controls, checked by the session first.
bool TrainingLab::Dispatch(const training::Command& command) {
	if (!session_.Apply(command)) return false;
	switch (command.action) {
	case Action::DummyPlan: s_replies.plan = command.plan; return true;
	case Action::ExportSlot:
		exportedSlot_ = session_.GetView().selected;
		exported_ = session_.Slot(exportedSlot_);
		++exportId_;
		return true;
	// The way back to the room the player waits in (F10, Back to room): the battle leaves as a call's count ends it.
	case Action::LeaveToRoom: return LeaveTrainingToRoom();
	// SFxT's lab has no position save, dummy settings (the pause menu's) or Combo check (TrainingFeatures).
	case Action::Place: case Action::Save: case Action::Restore: case Action::DummyState:
	case Action::ComboRecord: case Action::ComboStart: case Action::ComboStop: case Action::ComboPlay:
		return false;
	default: return true;
	}
}

void TrainingLab::LogPlaying() {
	const auto& view = session_.GetView();
	const int slot = training::PadPlaysDummy(view.mode) ? view.selected : view.active;
	if (view.mode == loggedMode_ && slot == loggedSlot_ && view.replying == loggedReply_) return;
	loggedMode_ = view.mode;
	loggedSlot_ = slot;
	loggedReply_ = view.replying;
	const char* what = view.mode == Mode::Idle ? "idle" : view.mode == Mode::Standby ? "standby" : view.mode == Mode::Recording ? "recording"
		: view.replying ? "reply" : "playback";
	sfxt::Log("training lab: %s, slot %d, Player %d", what, slot + 1, view.playbackSide + 1);
}

// Once an update, as its pads are read: the controls' commands, the input planned and the dummy's control. The lab opens
// at the first update whose live Setting names the sides' pad slots.
void TrainingLab::Step() {
	stepped_ = true;
	if (state_ == State::Closed) return;
	if (!live_ || !slots_) {
		Close(live_ != nullptr);
		return;
	}
	if (state_ == State::Waiting) Open();
	session_.SetReady(ready_);
	const int action = game::ReadDummyAction(live_);
	// A dummy action picked in the pause menu while the lab played the dummy stands, and the lab stops.
	if (control_.Reconcile(action)) {
		sfxt::Log("training lab: dummy action set to %d in the pause menu; the lab stops playing the dummy", action);
		session_.Apply({Action::Stop, session_.GetView().generation});
	}
	std::deque<training::Command> taken;
	std::vector<std::uint64_t> replaced;
	s_channel.Take(taken, replaced);
	training::RunBatch(training::PrepareBatch(taken, replaced, session_.GetView().generation), acks_,
		[this](const training::Command& command) { return Dispatch(command); });
	plan_ = training::PlanInput(session_.GetView(), s_controlsOpen.load());
	LogPlaying();
	switch (control_.Follow(plan_.suppliesDummy, action)) {
	case training::DummyControl::Step::Begin:
		kept_ = {game::ReadControl(live_, slots_->dummy[0]).value_or(game::PlayerControl{}),
			game::ReadControl(live_, slots_->dummy[1]).value_or(game::PlayerControl{})};
		if (WriteDummy(game::kLabControl, game::kLabControl))
			sfxt::Log("training lab: the dummy plays from its pad word (control kind %d device %d before; action %d)", kept_[0].kind,
				kept_[0].device, action);
		break;
	// A reset or the pause menu closing may set the control again from the action.
	case training::DummyControl::Step::Keep:
		if (game::ReadControl(live_, slots_->dummy[0]) != game::kLabControl || game::ReadControl(live_, slots_->dummy[1]) != game::kLabControl) {
			sfxt::Log("training lab: the dummy's control was set again by the game; the lab's again");
			WriteDummy(game::kLabControl, game::kLabControl);
		}
		break;
	case training::DummyControl::Step::End: GiveBack(); break;
	case training::DummyControl::Step::None: break;
	}
}

void TrainingLab::OnPads(game::PadWords& words) {
	if (!stepped_) Step();
	if (state_ != State::Open) return;
	const std::array<int, 2> sides{slots_->player, slots_->dummy[0]};
	if (plan_.read) {
		if (!prepared_) {
			prepared_ = true;
			training::Frame physical{};
			for (int side = 0; side < 2; ++side) physical[side].mapped = physical[side].raw = SwapHp(words[static_cast<std::size_t>(sides[side])]);
			output_ = session_.Prepare(physical);
			commit_ = true;
		}
		if (plan_.override) {
			auto& player = words[static_cast<std::size_t>(slots_->player)];
			player = (player & kMenuButtons) | (SwapHp(output_[0].raw) & ~kMenuButtons);
			// The dummy's point and partner play the one word: the tag is the dummy's too.
			for (const int dummy : slots_->dummy) words[static_cast<std::size_t>(dummy)] = SwapHp(output_[1].raw) & ~kMenuButtons;
		}
	}
	for (int side = 0; side < 2; ++side) recorded_[side] = SwapHp(words[static_cast<std::size_t>(sides[side])]);
}

void TrainingLab::AfterUpdate(void* system, const MeterPair& samples, const game::FighterFrames& fighters, const training::MeterView& meter) {
	live_ = game::LiveSetting(system);
	slots_ = game::ReadTrainingSlots(live_);
	ready_ = fighters.sides[0].valid && fighters.sides[1].valid;
	// An update whose pads the lab did not see still takes the controls' commands.
	if (!stepped_) Step();
	stepped_ = prepared_ = false;
	const bool commit = std::exchange(commit_, false);
	if (state_ != State::Open) return;
	// The input read in this update is the next one's to act on (the director's own one-frame lag).
	control_.Simulated();
	if (plan_.sample && ready_) {
		// The dummy as its stun is timed: SFxT gives no count of frames until a fighter can act, so the watch reads its
		// states alone.
		const training::DummySeen seen = s_replies.Watch(samples[1], samples[0].action, -1);
		// A playback's waits read the fight: its fighter free, a hit on the other.
		const int side = session_.GetView().playbackSide;
		const auto& own = samples[side];
		const auto& other = samples[1 - side];
		const auto& was = before_[1 - side];
		const bool hit = other.valid && training::ClassifyStatus(other.status) == training::Phase::Hit &&
			training::ClassifyStatus(was.status) != training::Phase::Hit;
		session_.Observe(own.valid && training::ClassifyStatus(own.status) == training::Phase::Neutral, hit, -1,
			training::ReplyLab::Due(session_, seen), false);
		before_ = samples;
		// Recorded for the facing the input was prepared with, then the new facing.
		if (commit) session_.Commit(output_);
		session_.SetFacing(!fighters.sides[0].facingLeft);
		const training::ReplyStep step = s_replies.Decide(seen, session_);
		if (step.none) sfxt::Log("training lab: no reply, no recording that is on can be one");
		if (step.started) sfxt::Log("training lab: reply begins (the dummy %s %d frames)", seen.held ? "free in" : "free for", seen.held ? seen.until : seen.free);
	}
	LogPlaying();
	Publish(&meter);
}

} // namespace sfxte
