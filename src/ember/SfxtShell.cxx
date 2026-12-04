// Ember's shell over SFxT (SfxtShell.hxx).
#include "ember/SfxtShell.hxx"

#include "ember/EmberHost.hxx"
#include "ember/SfxtCostumes.hxx"
#include "ember/SfxtFightChat.hxx"
#include "ember/SfxtGame.hxx"
#include "ember/SfxtOverlay.hxx"
#include "ember/SfxtPads.hxx"
#include "ember/SfxtSelectionScreen.hxx"
#include "ember/SfxtTraining.hxx"
#include "ember/SfxtTrainingHost.hxx"
#include "ember/SfxtTrainingHud.hxx"
#include "game/MenuFlow.hxx"
#include "sfxt/Sfxt.hxx"

#include "common/Localization.hxx"
#include "common/MenuInputCapture.hxx"
#include "common/NativeMenuLock.hxx"
#include "common/PadKind.hxx"
#include "common/TrainingCallInput.hxx"
#include "sf4e/sf4e__NetplayFacade.hxx"
#include "sf4e/sf4e__ShellHost.hxx"
#include "ui/ControllerNavigation.hxx"
#include "ui/GameMenu.hxx"
#include "ui/OverlayPresentation.hxx"
#include "ui/PassiveHint.hxx"
#include "ui/Theme.hxx"
#include "ui/TrainingInRoom.hxx"
#include "ui/Win32Input.hxx"

#include <imgui.h>

#include <memory>
#include <string>

namespace sfxte {

namespace {

namespace facade = sf4e::NetplayFacade;
namespace input = sf4e::input;
using Snapshot = facade::RuntimeSnapshot;

// SidecarLayer::standInView (UseStandInView): set once in DllMain, read by the game thread's frames.
void (*s_standInView)(sf4e::ui::ShellView& view) = nullptr;

// The pads between the game thread's pad update, which asks for opens and says where the game is, and the frame, which
// answers them (OverlayPresentation.hxx). Both are the game thread here; the class keeps the order all the same.
sf4e::ui::MenuPads s_menuPads;

// The game's own menu takes no input while a room is joined or a game is on its way, shown or not: the only way on
// from it is Ember's.
bool NativeMenuLocked(const Snapshot& snapshot)
{
	return snapshot.menuContext == input::MenuContext::MainMenu &&
		input::NativeMenuLockFor(snapshot.session.room, snapshot.session.match) != input::NativeMenuLock::None;
}

// SFxT's part of the shell's frame. Everything of the pick (what the shell says of it, the table page's steps, the
// Ready's pick and the pick screen) is the picker's (SfxtSelectionScreen.hxx): the player's, and Training's dummy's;
// the shell adds only what is not the pick's: the build, Ready at the main menu alone, and Training select's Start.
class SfxtShellGame final : public ember::ShellGame {
public:
	void FillView(const RuntimeSnapshot& snapshot, sf4e::ui::ShellView& view) override
	{
		view.canReady = view.canReady && snapshot.atMainMenu;
		view.build = *ReadBuildId();
		picker_.FillView(snapshot, view);
		view.dummySummary = dummyPicker_.Summary();
		if (s_standInView) s_standInView(view);
	}
	bool StepSelection(const sf4e::ui::SelectionStep& step, const RuntimeSnapshot& snapshot) override
	{
		return picker_.Step(step, snapshot);
	}
	// Training select's Start at the idle main menu (the host checks it): the game's Training with the player's team
	// against the dummy's, on the player's stage.
	void StartTraining(const RuntimeSnapshot&) override { StartTrainingFromSelect(); }
	void AddPick(sf4e::commands::Ready& ready) override { picker_.AddPick(ready); }
	void DrawSelection(bool dummy, const RuntimeSnapshot& snapshot) override { (dummy ? dummyPicker_ : picker_).Draw(snapshot); }
	// Every overlay frame: the runtime's Random roll into the pick (SfxtPicker::FollowRandom).
	void FollowRandom(const RuntimeSnapshot& snapshot) { picker_.FollowRandom(snapshot); }

private:
	SfxtPicker picker_;
	SfxtPicker dummyPicker_{Whose::Dummy};
};

// Go now on Training's call: Enter taken where the key arrives (the window procedure), as SF4 and SFV Ember take it, and
// the pad's View in the game's pad update. Game thread.
sf4e::ui::GoNowKey s_goNowKey;
input::GoNowPad s_goNowPad;

// The shell and what it keeps between frames. Game thread.
struct Shell {
	sf4e::ui::OverlayPresentation presentation;
	sf4e::ui::ControllerNavigation navigation;
	ember::ShellHost host;
	SfxtShellGame game;
	// The frame being drawn: the runtime's latest presentation, read once.
	std::shared_ptr<const facade::PresentationSnapshot> frame;
	sf4e::ui::MenuPads::Taken openRequest;
	// At the game's main menu last frame, and entered it with Ember not yet opened for that visit.
	bool atMenu = false, menuOpenPending = false, wasShown = false;
};

Shell& TheShell()
{
	static Shell shell;
	return shell;
}

// Before ImGui's frame: where the game is, the opens the pad asked for, and the pad's menu buttons.
void BeginFrame()
{
	Shell& shell = TheShell();
	if (!EmberRuntimeRunning()) {
		shell.frame.reset();
		return;
	}
	shell.frame = facade::GetPresentationSnapshotShared();
	const Snapshot& snapshot = *shell.frame->runtime;
	auto& presentation = shell.presentation;
	presentation.Update(snapshot.menuContext, snapshot.session.match, snapshot.offlineRequested, overlay::GameWindowFocused());
	// Entering the game's main menu opens Ember, as SF4 Ember's overlay opens over its main menu: at boot and back from
	// the game's own modes. Closed there with Start or F10, it stays closed until the menu is entered again.
	const bool atMenu = snapshot.menuContext == input::MenuContext::MainMenu;
	if (atMenu && !shell.atMenu) shell.menuOpenPending = true;
	if (!atMenu) shell.menuOpenPending = false;
	shell.atMenu = atMenu;
	if (shell.menuOpenPending && presentation.Available()) {
		shell.menuOpenPending = false;
		if (!presentation.Visible()) presentation.Open("the main menu");
	}
	shell.host.Summon(snapshot, presentation.Available(), [&](const char* why) { presentation.Open(why); });
	// Training select: Home's Training row, or the game's pause menu's Character Select (SfxtTraining), once the main
	// menu is back. Back to room from Training (F10): the room, not the page the shell was left on.
	if (presentation.Available() && TakeTrainingSelectRequest()) {
		presentation.Open("Training select");
		shell.host.Shell().ShowTraining();
	}
	if (presentation.Available() && TakeTrainingRoomReturn()) {
		presentation.Open("back to the room");
		shell.host.Shell().ShowPlay();
	}
	shell.openRequest = s_menuPads.Take();
	// The game's LIVE Battle item opens Online play (TakeMainMenuItem); Start's request opens or closes the shell.
	switch (shell.openRequest.kind) {
	case sf4e::ui::MenuPads::Kind::Play:
		if (presentation.Available()) {
			presentation.Open("the LIVE Battle item");
			// Online play out of a room (the shell's "online" screen), the room in one.
			if (snapshot.session.room == sf4e::netplay::RoomState::Idle) {
				shell.host.Shell().Navigation().Home();
				shell.host.Shell().Navigation().Push("online");
			} else {
				shell.host.Shell().ShowPlay();
			}
		}
		break;
	case sf4e::ui::MenuPads::Kind::Controls:
		switch (input::AnswerStart(presentation.Visible(), snapshot.menuContext, shell.host.Shell().TextEntryOpen())) {
		case input::StartAnswer::Open: presentation.Open("Start"); break;
		case input::StartAnswer::Close: presentation.Close("Start"); break;
		case input::StartAnswer::None: break;
		}
		break;
	case sf4e::ui::MenuPads::Kind::None:
	case sf4e::ui::MenuPads::Kind::Training: break;
	}
	// The shell navigates by its own rows, not ImGui's spatial navigation.
	ImGui::GetIO().ConfigFlags &= ~(ImGuiConfigFlags_NavEnableGamepad | ImGuiConfigFlags_NavEnableKeyboard);
	shell.navigation.Update(snapshot.menuController, input::ControllerMenuAvailable(snapshot.menuContext), presentation.Visible(),
		snapshot.inputCapture == input::Capture::Idle);
}

// "SFxT Ember / F10 or Start" over the game's main menu for its first seconds each time it is the game's alone again,
// unless the player turned Help's Show shortcut hint off. On the process clock.
void DrawOpenHint(const Snapshot& snapshot, const sf4e::ui::OverlayPresentation& presentation)
{
	static sf4e::ui::TimedHint hint(sf4e::ui::ShortcutHintSeconds);
	const bool due = snapshot.preferences.showShortcutHint && presentation.Available() && !presentation.Visible();
	sf4e::ui::DrawShortcutHint(sf4e::ui::ShortcutHintAlpha(hint.Left(due, GetTickCount64() / 1000.0)));
}

// The line a fight's netplay has for its player (a notice, a stalled or failing link), over the fight, as the match HUD's
// state line (ui/MatchHud): SFxT draws no strip of its own, so the line stands alone; with the shell open, only what
// explains a stalled or ending fight. The same rule as SFV Ember's DrawSfvMatchHud without its strip (SF4's
// overlay::MatchStripOf is in SF4's own target, not the library's shared one).
void DrawFightNotice(const sf4e::NetplayStatus& status, bool shellShown)
{
	sf4e::ui::MatchStripView line;
	line.notice = status.lastError;
	line.noticeSeverity = static_cast<int>(status.lastErrorSeverity);
	line.connectionWarning = status.connectionWarning;
	line.predictionStalled = status.predictionStalled;
	line.disconnectCountdownMs = status.disconnectCountdownMs;
	const bool severe = line.noticeSeverity >= 2 && !line.notice.empty();
	if (shellShown && !severe && !line.predictionStalled && !(line.connectionWarning && line.disconnectCountdownMs >= 0)) return;
	const int severity = severe ? 2 : (line.connectionWarning || line.predictionStalled) ? 1 : line.noticeSeverity;
	sf4e::ui::DrawMatchNotice(sf4e::ui::MatchStripStateLine(line), severity);
}

// Inside ImGui's frame: the shell shown, or its hidden work. Before the runtime runs, the main menu says Ember is starting
// (the game data's fingerprint or the helper's process is still on its way: a busy PC can take most of a minute).
overlay::OverlayUi::Shown Draw()
{
	Shell& shell = TheShell();
	if (!shell.frame) {
		if (EmberStarting() && sfxt::game::MainMenuInFront()) sf4e::ui::DrawMatchNotice(sf4e::loc::T("runtime.ember_starting"), 0);
		return {};
	}
	const Snapshot& snapshot = *shell.frame->runtime;
	auto& presentation = shell.presentation;
	// Who F10 is for: Ember's menu where it is available, else in a room's Training the lab's way back to the room (its
	// hotkeys: SfxtTrainingHost), else the game. In the game's editor (the shell away) it is Ember's way back: the editor
	// is left as the game's Back leaves it.
	const bool roomTraining = ReadTrainingView().available && snapshot.session.room == sf4e::netplay::RoomState::Joined;
	const sf4e::ui::F10Owner f10 = presentation.Available() ? sf4e::ui::F10Owner::Menu :
		roomTraining ? sf4e::ui::F10Owner::RoomTraining : sf4e::ui::F10Owner::Game;
	if (ImGui::IsKeyPressed(ImGuiKey_F10, false)) {
		if (costumes::PlayerInEditor()) costumes::LeaveEditor();
		else if (f10 != sf4e::ui::F10Owner::RoomTraining) presentation.Toggle("F10");
	}
	sf4e::ui::SetMenuInput({shell.navigation.Buttons(), ImGui::GetTime()});
	// The runtime fills the sample only while the pad can drive the menu; a frame it did not fill leaves the prompts.
	if (snapshot.menuController.deviceType >= 0)
		sf4e::ui::SetMenuGlyphs(snapshot.menuController.deviceType, snapshot.menuController.menu, snapshot.promptBrand);
	if (presentation.Reopened()) shell.host.Shell().ShowPlay();
	shell.game.FollowRandom(snapshot);
	if (shell.frame->ggpoSessionActive) DrawFightNotice(shell.frame->netplay, presentation.Visible());
	const sf4e::ui::FightChatSeat seat = fightchat::Seat(snapshot, presentation.Visible());
	// A quick line is for its moment: one asked while the shell is shown is dropped, not sent once it hides.
	const unsigned quickLines = fightchat::TakeQuickLines();
	if (presentation.Visible()) {
		if (const char* close = shell.host.Draw(snapshot, shell.frame->netplay, shell.navigation, shell.game, {}, seat))
			presentation.Close(close);
	} else {
		shell.host.Background(snapshot, shell.game, quickLines, seat);
		DrawOpenHint(snapshot, presentation);
	}
	DrawTrainingHud(snapshot, presentation.Visible(), shell.host.Shell().UnreadChat(), overlay::GameWindowFocused());
	s_menuPads.Publish(presentation.Visible(), shell.openRequest);
	if (presentation.Visible() != shell.wasShown) {
		shell.wasShown = presentation.Visible();
		sfxt::Log("shell: %s (%s), room %s, match %s", shell.wasShown ? "shown" : "hidden", presentation.Why(),
			input::RoomStateName(snapshot.session.room), input::MatchStateName(snapshot.session.match));
	}
	// The lab's controls take the mouse and the keys as Ember's menu does.
	return {presentation.Visible() || TrainingControlsOpen(), f10};
}

} // namespace

// The game's pad update, before its menus read the pads (game/MenuPadHold): Start on the menu's pad asks for the shell,
// fight chat samples the pad (SfxtFightChat), and the pads are held while the shell holds them, fight chat's message box
// is open or the game's menu is locked. Start reads as the menus' confirm too, so the press that asks for the shell is held
// in this very update (MenuPads holds from the request on).
bool HoldsMenuPads()
{
	if (!EmberRuntimeRunning()) return false;
	const auto snapshot = facade::GetRuntimeSnapshotShared();
	const bool fighting = sf4e::netplay::Fighting(snapshot->session.match);
	s_menuPads.Place(snapshot->menuContext, fighting);
	const input::Device& device = snapshot->inputDevice;
	const pads::Pad pad = device.type == input::PadXInput ? pads::Read(device.index) : pads::Pad{};
	const bool chatHolds = fightchat::PadUpdate(*snapshot, fighting, s_menuPads.Holds(), pad.directions | pad.physical);
	if (device.type == input::PadXInput) {
		const unsigned physical = pad.physical;
		static input::StartPress start;
		const bool allowed = input::ControllerOpensMenu(snapshot->menuContext) && snapshot->inputCapture == input::Capture::Idle;
		if (start.Update(allowed, physical) && (overlay::GameWindowFocused() || s_menuPads.StartOpens()))
			s_menuPads.Request(sf4e::ui::MenuPads::Kind::Controls);
		// Go now on Training's call: a fresh View while neither Ember's menu nor the game's pause menu has the pad (the
		// library's GoNowGate takes it only while a call is offered). Taken, the pads are held until View is released, so
		// the game never sees it (View resets the position in SFxT's Training).
		const bool had = s_goNowPad.Holds();
		s_goNowPad.Take((physical & input::xinput::View) != 0, input::TrainingGoNow(), snapshot->menuContext == input::MenuContext::OfflineTraining,
			!s_menuPads.Holds() && !ReadTrainingView().paused);
		if (s_goNowPad.Holds() && !had) sfxt::Log("shell: go now on the Training call (the pad's View)");
		// Training's lab: its chord opens its controls (or starts a recording on standby); its Start is not the pause's.
		if (!s_goNowPad.Holds() && snapshot->menuContext == input::MenuContext::OfflineTraining &&
			TrainingTakesPad(physical, overlay::GameWindowFocused()))
			return true;
	}
	return s_menuPads.Holds() || chatHolds || s_goNowPad.Holds() || TrainingControlsOpen() || NativeMenuLocked(*snapshot);
}

bool TakeMainMenuItem(int item)
{
	sfxt::Log("shell: the game's main menu item %d opens Online play", item);
	s_menuPads.Request(sf4e::ui::MenuPads::Kind::Play);
	return true;
}

namespace {

// Every window message before Ember's menus see it (`free`: the window has the focus and nothing of Ember's holds its
// keys): go now's Enter on Training's call unless the game's pause menu is up (the library's GoNowKey: a fresh press the
// call takes is the call's, and so are its repeats and its character; its release goes on), then fight chat's keys. As
// SF4 Ember's overlay decides them, in that order.
bool TakesMessage(UINT message, WPARAM w, LPARAM l, bool free)
{
	if (EmberRuntimeRunning() && s_goNowKey.Take(message, w, l, input::TrainingGoNow(), free && !ReadTrainingView().paused)) {
		if (message == WM_KEYDOWN && !(l & (1L << 30))) sfxt::Log("shell: go now on the Training call (Enter)");
		return true;
	}
	return fightchat::TakeMessage(message, w, l, free);
}

// The window lost the focus or the display is reset: fight chat lets its keys go, and the next Enter is a fresh one.
void Released()
{
	fightchat::Release();
	s_goNowKey.Reset();
}

// A key press at a main menu a room locks is kept from the game, as its pads are (a release still reaches it).
bool TakesKey(unsigned message, unsigned)
{
	if (!EmberRuntimeRunning() || message != WM_KEYDOWN) return false;
	const auto snapshot = facade::GetRuntimeSnapshotShared();
	return snapshot && NativeMenuLocked(*snapshot);
}

float InterfaceScale()
{
	if (!EmberRuntimeRunning()) return 1.f;
	const auto& preferences = facade::GetRuntimeSnapshotShared()->preferences;
	return preferences.interfaceScale * (preferences.tvMode ? 1.25f : 1.f);
}

} // namespace

bool ShellTakesPads()
{
	return s_menuPads.Takes();
}

bool ShellShown()
{
	return s_menuPads.Holds();
}

void AddShellPick(sf4e::commands::Ready& ready)
{
	TheShell().game.AddPick(ready);
}

void UseStandInView(void (*change)(sf4e::ui::ShellView& view))
{
	s_standInView = change;
}

overlay::OverlayUi ShellUi()
{
	overlay::OverlayUi ui;
	ui.beginFrame = BeginFrame;
	ui.draw = Draw;
	ui.takesKey = TakesKey;
	ui.takesMessage = TakesMessage;
	ui.holdsKeys = fightchat::HoldsKeys;
	ui.released = Released;
	ui.interfaceScale = InterfaceScale;
	return ui;
}

} // namespace sfxte
