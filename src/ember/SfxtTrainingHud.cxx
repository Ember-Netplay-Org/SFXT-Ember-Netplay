// Ember over SFxT's Training battle (SfxtTrainingHud.hxx): the library's room line and call band (ui/TrainingCallHud),
// placed for SFxT's HUD, and the frame meter (SfxtFrameMeter).
#include "ember/SfxtTrainingHud.hxx"

#include "ember/SfxtFrameMeter.hxx"
#include "ember/SfxtTraining.hxx"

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
	DrawFrameMeter(frame.battle.available && !shellShown && !frame.battle.paused && !call.called);
	sf4e::ui::DrawTrainingCall(frame, call, kCallPlace);
}

} // namespace sfxte
