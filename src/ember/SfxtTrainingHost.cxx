// Ember's Training lab on the overlay's side (SfxtTrainingHost.hxx), as SFV Ember's SfvTrainingHost.
#include "ember/SfxtTrainingHost.hxx"

#include "ember/SfxtHitboxes.hxx"
#include "ember/SfxtTraining.hxx"
#include "ember/SfxtTrainingLab.hxx"

#include "netplay/SettingsStore.hxx"
#include "sf4e/sf4e__GameAdapter.hxx"
#include "ui/GameMenu.hxx"
#include "ui/TrainingPanel.hxx"

#include <imgui.h>

#include <windows.h>

namespace sfxte {

namespace {

namespace training = sf4e::training;
namespace ui = sf4e::ui;

// The controls' one controller (the library's): the frame opens and closes them, the pad's chord asks, the window's
// focus ends them.
sf4e::input::TrainingControls s_controls;
// The chord's gesture with its owner.
sf4e::input::TrainingPadInput s_pad;
// The HUD shown (F5), and the controls open last frame.
bool s_hud = true;
bool s_wasOpen = false;

// Named apart from sf4e::training::Submit (SF4's runtime), which a call with a training::Command would also find by
// argument-dependent lookup.
bool SubmitToLab(training::Command command) {
	return SubmitTrainingLab(command);
}

} // namespace

void InstallTrainingHost() {
	// The lab's settings and named recordings in SFxT Ember's settings folder, as SF4 and SFV Ember keep them in theirs
	// (training.json, recordings).
	ui::SetTrainingDirectory(sf4e::netplay::SettingsStore::DefaultDirectory());
	ui::SetTrainingFeatures(ember::game::Game().caps.trainingFeatures);
	InstallTrainingLab();
}

bool TrainingControlsOpen() {
	return s_controls.Open();
}

void TrainingFocus(bool focused) {
	if (focused) s_controls.GainFocus();
	else s_controls.LoseFocus();
}

bool TrainingTakesPad(unsigned physical, bool focused) {
	const TrainingView battle = ReadTrainingView();
	if (!battle.available || !focused) {
		s_pad.Reset();
		return false;
	}
	const training::View lab = ReadTrainingLab();
	const float place[2] = {lab.x[0], lab.x[1]};
	const auto result = s_pad.Update(physical, s_controls, GetTickCount64() / 1000.0,
		battle.leavingIn > 0 ? sf4e::input::TrainingCall::Called : sf4e::input::TrainingCall::None, {battle.generation, s_controls.Epoch()},
		place, training::ChordStartsRecording(lab.mode), battle.paused);
	if (result.events.record) {
		sf4e::input::TrainingPadEvent event;
		event.kind = sf4e::input::TrainingPadEvent::Kind::Record;
		event.generation = result.owner.generation;
		event.epoch = result.owner.epoch;
		s_controls.Post(event);
	}
	// The controls hold the pad while open, as Ember's menu does; the chord's Start never reaches the game's pause.
	return s_controls.Open() || (result.events.owned & sf4e::input::PhysicalStart) != 0;
}

void DrawTrainingLab(bool available, bool shellShown, bool paused, bool focused, bool called, const ui::TrainingRoomStatus& room) {
	const training::View view = ReadTrainingLab();
	const bool lab = available && view.available;
	if (!lab || !focused || called || shellShown) s_controls.Close();
	const auto pads = s_controls.Take();
	if (!lab) {
		SetTrainingLabControlsOpen(false);
		s_wasOpen = false;
		return;
	}
	ui::ServeTrainingRecordings(view);
	const ImGuiIO& io = ImGui::GetIO();
	if (focused && !shellShown) {
		for (const auto& pad : pads)
			if (pad.generation == view.generation && s_controls.Current(pad)) ui::ApplyTrainingPadEvent(view, SubmitToLab, s_controls, pad, called);
		// F7 on a recorded slot: the session asked about overwriting it.
		if (sf4e::input::TrainingControls::Token asked; ui::TakeOverwriteAsk(view, asked) && !called) ui::OpenTrainingRecordings(s_controls, asked);
		if (!io.WantTextInput && !io.KeyAlt) {
			if (ImGui::IsKeyPressed(ImGuiKey_F6, false) && !called) s_controls.Toggle(s_controls.Sample());
			if (ImGui::IsKeyPressed(ImGuiKey_F5, false)) s_hud = !s_hud;
		}
		// The dummy's plan each battle. F10 goes back to the room in a room's Training (the shell's), not under the call.
		ui::TrainingHotkeys(view, SubmitToLab, room.InRoom() && !called);
		if (ui::TrainingPressesAct(s_controls, called) && !io.WantTextInput && !io.KeyAlt) {
			if (ImGui::IsKeyPressed(static_cast<ImGuiKey>(ImGuiKey_F1 + ui::TrainingRecordKey), false))
				ui::TrainingRecordPress(view, SubmitToLab, s_controls.Sample());
			if (ImGui::IsKeyPressed(static_cast<ImGuiKey>(ImGuiKey_F1 + ui::TrainingPlayKey), false)) ui::TrainingPlayPress(view, SubmitToLab);
		}
	}
	const bool open = s_controls.Open();
	// The controls opening interrupt standby, a recording or a playback, once per opening.
	if (open && !s_wasOpen) SubmitToLab({training::Action::Interrupt, view.generation});
	s_wasOpen = open;
	SetTrainingLabControlsOpen(open);
	// The boxes behind every window, then the HUD (the meter as the player set it, the lab's strips), never over the
	// game's pause.
	if (!paused && s_hud && ui::TrainingMeterOptions().hitboxes) DrawHitboxes();
	if (!shellShown && !paused && s_hud) ui::DrawTrainingHud(view, called, room.InRoom());
	if (open) {
		ui::TakeForwardedMenuAction();
		ui::DrawTrainingFlyout(view, SubmitToLab, room);
		if (ui::TakeForwardedMenuAction().kind == ui::MenuAction::Close) s_controls.Close();
	}
}

} // namespace sfxte
