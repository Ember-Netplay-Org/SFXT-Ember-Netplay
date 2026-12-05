// Training's layer of Ember's overlay (SfxtTrainingLayer.hxx).
#include "ember/SfxtTrainingLayer.hxx"

#include "ember/SfxtTraining.hxx"
#include "ember/SfxtTrainingHost.hxx"
#include "sfxt/Sfxt.hxx"

#include "common/MenuInputCapture.hxx"
#include "common/PadKind.hxx"
#include "common/TrainingCallInput.hxx"
#include "ui/TrainingCallHud.hxx"
#include "ui/TrainingInRoom.hxx"
#include "ui/Win32Input.hxx"

namespace sfxte::traininglayer {

namespace {

namespace input = sf4e::input;

// Go now on Training's call: Enter taken where the key arrives (the window procedure), the pad's View in the game's pad
// update.
sf4e::ui::GoNowKey s_goNowKey;
input::GoNowPad s_goNowPad;
// The game's window had the focus last frame: losing it closes the lab's controls.
bool s_wasFocused = true;

// The room line under SFxT's life bars, timer and the partners' portraits; the band across the middle of the screen,
// above the fighters' heads.
constexpr sf4e::ui::TrainingCallPlace kCallPlace{.23f, .40f};

} // namespace

bool OwnsF10(const Snapshot& snapshot)
{
	return ReadTrainingView().available && snapshot.session.room == sf4e::netplay::RoomState::Joined;
}

bool PadUpdate(const Snapshot& snapshot, std::optional<unsigned> xinput, bool menuHolds, bool focused)
{
	const bool training = snapshot.menuContext == input::MenuContext::OfflineTraining;
	if (xinput) {
		// Go now: a fresh View while neither Ember's menu nor the game's pause menu has the pad (the library's GoNowGate
		// takes it only while a call is offered).
		const bool had = s_goNowPad.Holds();
		s_goNowPad.Take((*xinput & input::xinput::View) != 0, input::TrainingGoNow(), training, !menuHolds && !ReadTrainingView().paused);
		if (s_goNowPad.Holds() && !had) sfxt::Log("shell: go now on the Training call (the pad's View)");
		// The lab's chord opens its controls (or starts a recording on standby); its Start is not the pause's.
		if (!s_goNowPad.Holds() && training && TrainingTakesPad(*xinput, focused)) return true;
	}
	return s_goNowPad.Holds() || TrainingControlsOpen();
}

bool ControlsOpen()
{
	return TrainingControlsOpen();
}

bool TakeMessage(UINT message, WPARAM w, LPARAM l, bool free)
{
	if (!s_goNowKey.Take(message, w, l, input::TrainingGoNow(), free && !ReadTrainingView().paused)) return false;
	if (message == WM_KEYDOWN && !(l & (1L << 30))) sfxt::Log("shell: go now on the Training call (Enter)");
	return true;
}

void Release()
{
	s_goNowKey.Reset();
}

bool Draw(const Snapshot& snapshot, bool shellShown, unsigned unread, bool focused)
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
	if (focused != s_wasFocused) TrainingFocus(focused);
	s_wasFocused = focused;
	DrawTrainingLab(frame.battle.available, shellShown, frame.battle.paused, focused, call.called, call.room);
	sf4e::ui::DrawTrainingCall(frame, call, kCallPlace);
	return TrainingControlsOpen();
}

} // namespace sfxte::traininglayer
