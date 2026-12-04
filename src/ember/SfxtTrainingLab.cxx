// Ember's Training lab over SFxT's Training battle (SfxtTrainingLab.hxx).
#include "ember/SfxtTrainingLab.hxx"

#include "ember/SfxtPickStore.hxx"
#include "ember/SfxtTraining.hxx"
#include "game/TrainingPads.hxx"
#include "sfxt/Sfxt.hxx"

#include "training/LabCore.hxx"
#include "training/RecordingBank.hxx"

#include <atomic>
#include <deque>
#include <optional>
#include <vector>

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

// What the lab does in one Training battle. Game thread only.
struct Lab {
	bool open = false;
	std::uint64_t battle = 0;
	training::Session session;
	training::DummyControl control;
	training::Acks acks;
	// This update: stepped (commands taken, input planned), the planned input, the frame prepared from the pads, and
	// whether it is to be committed after the update.
	bool stepped = false, prepared = false, commit = false;
	training::InputPlan plan;
	training::Frame output{};
	// Each side's word as the battle took it (the lab's words).
	std::array<unsigned, 2> recorded{};
	// Both fighters as the last update left them (a playback's hit cue).
	std::array<training::FighterSample, 2> before{};
	// The dummy's two player records' control before the lab took it (DummyControl's Begin).
	std::array<game::PlayerControl, 2> kept{};
	// ExportSlot's frames, handed to the controls once per request.
	std::uint64_t exportId = 0;
	int exportedSlot = -1;
	std::vector<training::Input> exported;
	// What Ember plays, as the log names it.
	Mode loggedMode = Mode::Idle;
	int loggedSlot = -1;
	bool loggedReply = false;
};

// The battle as the last update left it: its live Setting and the pad slots of the two sides, whether both fighters
// read, for the next update's pads.
struct Battle {
	std::uint8_t* live = nullptr;
	std::optional<game::TrainingSlots> slots;
	bool ready = false;
};

Lab s_lab;
Battle s_battle;
// The dummy teams' slots, kept between battles (by the dummy's point), and the reply's plan and draws, which outlive a
// battle. Game thread only.
training::RecordingBanks s_banks;
training::ReplyLab s_replies;
// Where the controls meet the game thread.
training::LabChannel s_channel;
std::atomic<bool> s_controlsOpen{false};

void Publish(const training::MeterView* meter) {
	const TrainingView battle = ReadTrainingView();
	s_channel.Publish([&](training::View& view) {
		view = s_lab.session.GetView();
		if (meter) view.meter = *meter;
		view.leavingIn = battle.leavingIn;
		view.leavingCall = battle.leavingCall;
		view.acks = s_lab.acks;
		view.exportId = s_lab.exportId;
		view.exportedSlot = s_lab.exportedSlot;
		view.exported = s_lab.exported;
	});
}

// The dummy's two player records (its point's and its partner's, often one record).
bool WriteDummy(const game::PlayerControl& point, const game::PlayerControl& partner) {
	const game::TrainingSlots& slots = *s_battle.slots;
	return game::WriteControl(s_battle.live, slots.dummy[0], point) && game::WriteControl(s_battle.live, slots.dummy[1], partner);
}

void GiveBack() {
	if (s_battle.live && s_battle.slots && WriteDummy(s_lab.kept[0], s_lab.kept[1]))
		sfxt::Log("training lab: the dummy's control back to kind %d device %d", s_lab.kept[0].kind, s_lab.kept[0].device);
	else sfxt::Log("training lab: the dummy's control could not be given back (the battle has gone)");
}

void Open(std::uint64_t battle) {
	s_lab = Lab{};
	s_lab.open = true;
	s_lab.battle = battle;
	// The dummy's slots from the last battle with this dummy (Training select's: the game's own select is never shown).
	const int fighter = CurrentPick(Whose::Dummy).team.point.id;
	const bool kept = s_banks.Holds(fighter);
	s_lab.session.Enter(s_banks.Attach(fighter));
	s_replies.Close();
	s_replies.Seed(s_lab.session);
	const game::TrainingSlots& slots = *s_battle.slots;
	const std::optional<game::PlayerControl> control = game::ReadControl(s_battle.live, slots.dummy[0]);
	sfxt::Log("training lab: battle %llu, the dummy's slots %s; pad words: player %d, dummy %d and %d; the dummy's control kind %d "
			  "device %d, action %d",
		static_cast<unsigned long long>(battle), kept ? "kept from its last battle" : "empty", slots.player, slots.dummy[0], slots.dummy[1],
		control ? control->kind : -9, control ? control->device : -9, game::ReadDummyAction(s_battle.live));
	Publish(nullptr);
}

// `live`: the battle is still the one the lab played (its control goes back).
void Close(bool live) {
	if (!s_lab.open) return;
	if (s_lab.control.Release() && live) GiveBack();
	s_banks.Detach(s_lab.session.TakeBank());
	s_replies.Close();
	sfxt::Log("training lab: battle %llu closed", static_cast<unsigned long long>(s_lab.battle));
	s_lab = Lab{};
	s_channel.Close(s_lab.session.GetView());
}

// One command from the controls, checked by the session first.
bool Dispatch(const training::Command& command) {
	if (!s_lab.session.Apply(command)) return false;
	switch (command.action) {
	case Action::DummyPlan: s_replies.plan = command.plan; return true;
	case Action::ExportSlot:
		s_lab.exportedSlot = s_lab.session.GetView().selected;
		s_lab.exported = s_lab.session.Slot(s_lab.exportedSlot);
		++s_lab.exportId;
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

void LogPlaying() {
	const auto& view = s_lab.session.GetView();
	const int slot = training::PadPlaysDummy(view.mode) ? view.selected : view.active;
	if (view.mode == s_lab.loggedMode && slot == s_lab.loggedSlot && view.replying == s_lab.loggedReply) return;
	s_lab.loggedMode = view.mode;
	s_lab.loggedSlot = slot;
	s_lab.loggedReply = view.replying;
	const char* what = view.mode == Mode::Idle ? "idle" : view.mode == Mode::Standby ? "standby" : view.mode == Mode::Recording ? "recording"
		: view.replying ? "reply" : "playback";
	sfxt::Log("training lab: %s, slot %d, Player %d", what, slot + 1, view.playbackSide + 1);
}

// Once an update, as its pads are read: the battle followed, the controls' commands, the input planned and the
// dummy's control.
void Step() {
	s_lab.stepped = true;
	const TrainingView battle = ReadTrainingView();
	if (!battle.available || !s_battle.live || !s_battle.slots) {
		Close(s_battle.live != nullptr);
		return;
	}
	if (!s_lab.open || s_lab.battle != battle.generation) {
		Close(false);
		Open(battle.generation);
	}
	auto& session = s_lab.session;
	session.SetReady(s_battle.ready);
	const int action = game::ReadDummyAction(s_battle.live);
	// A dummy action picked in the pause menu while the lab played the dummy stands, and the lab stops.
	if (s_lab.control.Reconcile(action)) {
		sfxt::Log("training lab: dummy action set to %d in the pause menu; the lab stops playing the dummy", action);
		session.Apply({Action::Stop, session.GetView().generation});
	}
	std::deque<training::Command> taken;
	std::vector<std::uint64_t> replaced;
	s_channel.Take(taken, replaced);
	training::RunBatch(training::PrepareBatch(taken, replaced, session.GetView().generation), s_lab.acks, Dispatch);
	s_lab.plan = training::PlanInput(session.GetView(), s_controlsOpen.load());
	LogPlaying();
	const game::TrainingSlots& slots = *s_battle.slots;
	switch (s_lab.control.Follow(s_lab.plan.suppliesDummy, action)) {
	case training::DummyControl::Step::Begin:
		s_lab.kept = {game::ReadControl(s_battle.live, slots.dummy[0]).value_or(game::PlayerControl{}),
			game::ReadControl(s_battle.live, slots.dummy[1]).value_or(game::PlayerControl{})};
		if (WriteDummy(game::kLabControl, game::kLabControl))
			sfxt::Log("training lab: the dummy plays from its pad word (control kind %d device %d before; action %d)", s_lab.kept[0].kind,
				s_lab.kept[0].device, action);
		break;
	// A reset or the pause menu closing may set the control again from the action.
	case training::DummyControl::Step::Keep:
		if (game::ReadControl(s_battle.live, slots.dummy[0]) != game::kLabControl ||
			game::ReadControl(s_battle.live, slots.dummy[1]) != game::kLabControl) {
			sfxt::Log("training lab: the dummy's control was set again by the game; the lab's again");
			WriteDummy(game::kLabControl, game::kLabControl);
		}
		break;
	case training::DummyControl::Step::End: GiveBack(); break;
	case training::DummyControl::Step::None: break;
	}
}

// Each frame's pad words of an offline battle (game::TrainingPads): the lab's input in the two sides' words.
void OnPads(game::PadWords& words) {
	if (!ReadTrainingView().available) return;
	if (!s_lab.stepped) Step();
	if (!s_lab.open || !s_battle.slots) return;
	const game::TrainingSlots& slots = *s_battle.slots;
	const std::array<int, 2> sides{slots.player, slots.dummy[0]};
	if (s_lab.plan.read) {
		if (!s_lab.prepared) {
			s_lab.prepared = true;
			training::Frame physical{};
			for (int side = 0; side < 2; ++side) physical[side].mapped = physical[side].raw = SwapHp(words[static_cast<std::size_t>(sides[side])]);
			s_lab.output = s_lab.session.Prepare(physical);
			s_lab.commit = true;
		}
		if (s_lab.plan.override) {
			auto& player = words[static_cast<std::size_t>(slots.player)];
			player = (player & kMenuButtons) | (SwapHp(s_lab.output[0].raw) & ~kMenuButtons);
			// The dummy's point and partner play the one word: the tag is the dummy's too.
			for (const int dummy : slots.dummy) words[static_cast<std::size_t>(dummy)] = SwapHp(s_lab.output[1].raw) & ~kMenuButtons;
		}
	}
	for (int side = 0; side < 2; ++side) s_lab.recorded[side] = SwapHp(words[static_cast<std::size_t>(sides[side])]);
}

} // namespace

void InstallTrainingLab() {
	game::SetPadsOwner(&OnPads);
}

training::View ReadTrainingLab() {
	return s_channel.Read();
}

bool SubmitTrainingLab(const training::Command& command) {
	return s_channel.Submit(command);
}

void SetTrainingLabControlsOpen(bool open) {
	s_controlsOpen = open;
}

void CloseTrainingLab() {
	Close(s_battle.live != nullptr);
}

std::array<unsigned, 2> TrainingLabInputs() {
	return s_lab.recorded;
}

void TrainingLabAfterUpdate(void* system, const std::array<training::FighterSample, 2>& samples, const game::FighterFrames& fighters,
	const training::MeterView& meter) {
	s_battle.live = game::LiveSetting(system);
	s_battle.slots = game::ReadTrainingSlots(s_battle.live);
	s_battle.ready = fighters.sides[0].valid && fighters.sides[1].valid;
	// An update whose pads the lab did not see still takes the controls' commands.
	if (!s_lab.stepped) Step();
	s_lab.stepped = s_lab.prepared = false;
	const bool commit = s_lab.commit;
	s_lab.commit = false;
	if (!s_lab.open) return;
	auto& session = s_lab.session;
	// The input read in this update is the next one's to act on (the director's own one-frame lag).
	s_lab.control.Simulated();
	if (s_lab.plan.sample && s_battle.ready) {
		// The dummy as its stun is timed: SFxT gives no count of frames until a fighter can act, so the watch reads its
		// states alone.
		const training::DummySeen seen = s_replies.Watch(samples[1], samples[0].action, -1);
		// A playback's waits read the fight: its fighter free, a hit on the other.
		const int side = session.GetView().playbackSide;
		const auto& own = samples[side];
		const auto& other = samples[1 - side];
		const auto& was = s_lab.before[1 - side];
		const bool hit = other.valid && training::ClassifyStatus(other.status) == training::Phase::Hit &&
			training::ClassifyStatus(was.status) != training::Phase::Hit;
		session.Observe(own.valid && training::ClassifyStatus(own.status) == training::Phase::Neutral, hit, -1,
			training::ReplyLab::Due(session, seen), false);
		s_lab.before = samples;
		// Recorded for the facing the input was prepared with, then the new facing.
		if (commit) session.Commit(s_lab.output);
		session.SetFacing(!fighters.sides[0].facingLeft);
		const training::ReplyStep step = s_replies.Decide(seen, session);
		if (step.none) sfxt::Log("training lab: no reply, no recording that is on can be one");
		if (step.started) sfxt::Log("training lab: reply begins (the dummy %s %d frames)", seen.held ? "free in" : "free for", seen.held ? seen.until : seen.free);
	}
	LogPlaying();
	Publish(&meter);
}

} // namespace sfxte
