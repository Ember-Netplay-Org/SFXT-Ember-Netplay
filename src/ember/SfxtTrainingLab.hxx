#pragma once

// Ember's Training lab over SFxT's Training battle (docs/design/EMBER_TRAINING.md, "The lab"), as SFV Ember's
// SfvTrainingLab is over SFV's: dummy recording and playback in eight slots and the dummy's reply, the library's model
// (training/TrainingSession.hxx, DummyReply.hxx, LabCore.hxx) on SFxT's battle. The controls and the HUD are the
// library's too, drawn by SfxtTrainingHost.
//
// Where the game is touched, all of it only in the Training battle that owns the lab (SfxtTrainingBattle):
//   - each frame, the director's pad words after the game's last writer (game::TrainingPads): on standby and while
//     recording the player's word plays the dummy and the player stands; a playback or a reply puts the slot's frames in
//     the dummy's words (its point's and its partner's: the tag is the dummy's too), turned for its facing. Otherwise
//     nothing is written and the game's own dummy plays;
//   - while the lab supplies the dummy's input, the dummy's two player records in the battle's live Setting play their
//     pad word with no device (game::kLabControl), from the first frame the lab supplies to the one after the last, then
//     get back what they had (training::DummyControl). A dummy action chosen in the pause menu meanwhile stands, and the
//     lab stops; a reset that puts the game's control back is overwritten again while the lab plays.
// The game's own record and playback (the pause menu's one slot) stay the game's, beside the lab, as SFV Ember leaves
// SFV's. What outlives a battle is this module's: the dummy teams' slots, the reply's plan, and the channel the controls
// and the HUD meet the lab through. Game thread, but for the channel's calls.

#include "ember/SfxtMeterSample.hxx"
#include "game/FighterReader.hxx"
#include "game/TrainingPads.hxx"

#include "training/FrameMeter.hxx"
#include "training/TrainingSession.hxx"

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace sfxte {

// The lab as the controls and the HUD read it, and what they send it. Any thread.
sf4e::training::View ReadTrainingLab();
bool SubmitTrainingLab(const sf4e::training::Command& command);
// Each frame: Ember's lab controls are open, which hold the pad (standby and recording wait; a playback goes on).
void SetTrainingLabControlsOpen(bool open);

// The lab's hold on one Training battle, from the battle's first update to its last. Game thread.
class TrainingLab {
public:
	explicit TrainingLab(std::uint64_t battle);
	// The lab closes; the battle is gone, so nothing of it is written (Leave gives the dummy back first while it runs).
	~TrainingLab();
	TrainingLab(const TrainingLab&) = delete;
	TrainingLab& operator=(const TrainingLab&) = delete;

	// Each frame's pad words of the battle: the lab's input in the two sides' words.
	void OnPads(sfxt::game::PadWords& words);
	// After each update: the battle's System, the fighters as the meter's samples and as read, and the meter's view, which
	// the lab publishes with its own.
	void AfterUpdate(void* system, const MeterPair& samples, const sfxt::game::FighterFrames& fighters,
		const sf4e::training::MeterView& meter);
	// Each side's input as the battle took it in this update (the lab's words), for the meter's input lanes.
	const std::array<unsigned, 2>& Inputs() const { return recorded_; }
	// The battle leaves (it still updates): the dummy's control goes back to it, and the lab closes.
	void Leave();

private:
	void Open();
	void Close(bool live);
	void Step();
	bool Dispatch(const sf4e::training::Command& command);
	void LogPlaying();
	void Publish(const sf4e::training::MeterView* meter);
	bool WriteDummy(const sfxt::game::PlayerControl& point, const sfxt::game::PlayerControl& partner);
	void GiveBack();

	std::uint64_t battle_;
	// Waiting for an update whose live Setting names the sides' pad slots, open, or closed for good (the battle leaves,
	// or its slots could no longer be read).
	enum class State { Waiting, Open, Closed };
	State state_ = State::Waiting;
	// The battle as the last update left it: its live Setting and the pad slots of the two sides, whether both fighters
	// read, for the next update's pads.
	std::uint8_t* live_ = nullptr;
	std::optional<sfxt::game::TrainingSlots> slots_;
	bool ready_ = false;
	sf4e::training::Session session_;
	sf4e::training::DummyControl control_;
	sf4e::training::Acks acks_;
	// This update: stepped (commands taken, input planned), the planned input, the frame prepared from the pads, and
	// whether it is to be committed after the update.
	bool stepped_ = false, prepared_ = false, commit_ = false;
	sf4e::training::InputPlan plan_;
	sf4e::training::Frame output_{};
	// Each side's word as the battle took it (the lab's words).
	std::array<unsigned, 2> recorded_{};
	// Both fighters as the last update left them (a playback's hit cue).
	std::array<sf4e::training::FighterSample, 2> before_{};
	// The dummy's two player records' control before the lab took it (DummyControl's Begin).
	std::array<sfxt::game::PlayerControl, 2> kept_{};
	// ExportSlot's frames, handed to the controls once per request.
	std::uint64_t exportId_ = 0;
	int exportedSlot_ = -1;
	std::vector<sf4e::training::Input> exported_;
	// What Ember plays, as the log names it.
	sf4e::training::Mode loggedMode_ = sf4e::training::Mode::Idle;
	int loggedSlot_ = -1;
	bool loggedReply_ = false;
};

} // namespace sfxte
