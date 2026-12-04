// Ember over SFxT's Training battle (SfxtTrainingHud.hxx): the lab's keys, controls and HUD (SfxtTrainingHost, with the
// frame meter), then the library's room line and call band (ui/TrainingCallHud) over them, placed for SFxT's HUD.
#include "ember/SfxtTrainingHud.hxx"

#include "ember/SfxtTraining.hxx"
#include "ember/SfxtTrainingHost.hxx"

#include "ui/TrainingCallHud.hxx"

namespace sfxte {

namespace {

// The room line under SFxT's life bars, timer and the partners' portraits; the band across the middle of the screen,
// above the fighters' heads.
constexpr sf4e::ui::TrainingCallPlace kCallPlace{.23f, .40f};

} // namespace

void DrawTrainingHud(const sf4e::NetplayFacade::RuntimeSnapshot& snapshot, bool shellShown, unsigned unread, bool focused)
{
	sf4e::ui::TrainingCallFrame frame;
	if (snapshot.session.room == sf4e::netplay::RoomState::Joined) frame.room = &snapshot.Room();
	frame.call = snapshot.trainingCall;
	frame.battle = ReadTrainingView();
	frame.unread = unread;
	frame.shellShown = shellShown;
	frame.focused = focused;
	frame.device = snapshot.inputDevice;
	const sf4e::ui::TrainingCallHud call = sf4e::ui::DescribeTrainingCall(frame);
	// Losing the window's focus closes the lab's controls.
	static bool wasFocused = true;
	if (focused != wasFocused) TrainingFocus(focused);
	wasFocused = focused;
	DrawTrainingLab(frame.battle.available, shellShown, frame.battle.paused, focused, call.called, call.room);
	sf4e::ui::DrawTrainingCall(frame, call, kCallPlace);
}

} // namespace sfxte
