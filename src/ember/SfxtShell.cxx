// Ember's shell over SFxT (SfxtShell.hxx).
#include "ember/SfxtShell.hxx"

#include "ember/EmberHost.hxx"
#include "ember/RoomBattle.hxx"
#include "ember/SfxtCostumes.hxx"
#include "ember/SfxtFightChat.hxx"
#include "ember/SfxtGame.hxx"
#include "ember/SfxtOverlay.hxx"
#include "ember/SfxtPads.hxx"
#include "ember/SfxtReplays.hxx"
#include "ember/SfxtSelectionScreen.hxx"
#include "ember/SfxtTraining.hxx"
#include "ember/SfxtTrainingLayer.hxx"
#include "game/MenuFlow.hxx"
#include "sfxt/Sfxt.hxx"

#include "common/Localization.hxx"
#include "common/MenuBackdropRules.hxx"
#include "common/MenuInputCapture.hxx"
#include "common/NativeMenuLock.hxx"
#include "common/PadKind.hxx"
#include "sf4e/sf4e__MatchStrip.hxx"
#include "sf4e/sf4e__NetplayFacade.hxx"
#include "sf4e/sf4e__ShellHost.hxx"
#include "ui/ControllerNavigation.hxx"
#include "ui/GameMenu.hxx"
#include "ui/MenuBackdrop.hxx"
#include "ui/OverlayPresentation.hxx"
#include "ui/PassiveHint.hxx"
#include "ui/Theme.hxx"
#include "ui/Win32Input.hxx"

#include <imgui.h>

#include <cstdint>
#include <memory>
#include <optional>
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
		// Borderless fills the monitor at the game's own resolution (SfxtDisplayWindow): its row says so.
		view.borderlessDetail = "player.borderless_detail_window";
		picker_.FillView(snapshot, view);
		view.dummySummary = dummyScreen_.Summary();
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
	void DrawSelection(bool dummy, const RuntimeSnapshot& snapshot) override { (dummy ? dummyScreen_ : playerScreen_).Draw(snapshot); }
	// Every overlay frame: the runtime's Random roll into the pick (SfxtPicker::FollowRandom).
	void FollowRandom(const RuntimeSnapshot& snapshot) { picker_.FollowRandom(snapshot); }

private:
	SfxtPicker picker_;
	PickScreen playerScreen_{Whose::Player};
	PickScreen dummyScreen_{Whose::Dummy};
};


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
	// The replays started and ended so far (SfxtReplays' Status: logOpens, returns), as this shell last followed them.
	std::uint64_t replayStarts = 0, replayEnds = 0;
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
	// A replay played from Replays (SfxtReplays): Ember's menu steps aside for it, and comes back on Replays once the
	// main menu is back, as SF4 Ember's overlay does around the game's battle log.
	if (snapshot.replays.logOpens != shell.replayStarts) {
		shell.replayStarts = snapshot.replays.logOpens;
		presentation.Close("a replay plays");
	}
	if (snapshot.replays.returns != shell.replayEnds) {
		shell.replayEnds = snapshot.replays.returns;
		shell.menuOpenPending = false;
		presentation.Open("the replay ended");
		shell.host.Shell().ShowReplays();
	}
	shell.host.Summon(snapshot, presentation.Available(), [&](const char* why) { presentation.Open(why); });
	// What Training asks of the shell (SfxtTraining), once the shell can open: Training select (Home's Training row, the
	// game's pause menu's Character Select), or the room, not the page the shell was left on (F10's Back to room).
	if (presentation.Available()) {
		switch (TakeTrainingShellOpen()) {
		case TrainingShellOpen::Select:
			presentation.Open("Training select");
			shell.host.Shell().ShowTraining();
			break;
		case TrainingShellOpen::Room:
			presentation.Open("back to the room");
			shell.host.Shell().ShowPlay();
			break;
		case TrainingShellOpen::None: break;
		}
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
	// The shell navigates by its own rows, not ImGui's spatial navigation; the pad drives the lab's controls as it drives
	// the shell (as SF4 Ember's overlay hands them its buttons).
	ImGui::GetIO().ConfigFlags &= ~(ImGuiConfigFlags_NavEnableGamepad | ImGuiConfigFlags_NavEnableKeyboard);
	shell.navigation.Update(snapshot.menuController, input::ControllerMenuAvailable(snapshot.menuContext),
		presentation.Visible() || traininglayer::ControlsOpen(), snapshot.inputCapture == input::Capture::Idle);
}

// "SFxT Ember / F10 or Start" over the game's main menu for its first seconds each time it is the game's alone again,
// unless the player turned Help's Show shortcut hint off. On the process clock.
void DrawOpenHint(const Snapshot& snapshot, const sf4e::ui::OverlayPresentation& presentation)
{
	static sf4e::ui::TimedHint hint(sf4e::ui::ShortcutHintSeconds);
	const bool due = snapshot.preferences.showShortcutHint && presentation.Available() && !presentation.Visible();
	sf4e::ui::DrawShortcutHint(sf4e::ui::ShortcutHintAlpha(hint.Left(due, GetTickCount64() / 1000.0)));
}

// Stop watching over a replay whose session plays, Ember's menu hidden (SfxtReplays.hxx: Capabilities::replayStop): Esc
// asks it with the game window in front, as the pad's View does in the pad update (HoldsMenuPads), and "View / Esc:
// Stop watching" shows at the top of the picture for the fight's first seconds, fading as the open hint does.
void FollowReplayStop(const sf4e::replaytransport::View& playback)
{
	static sf4e::ui::TimedHint hint(sf4e::ui::ShortcutHintSeconds);
	const bool acts = StopActs(playback);
	const ImGuiIO& io = ImGui::GetIO();
	if (acts && overlay::GameWindowFocused() && !io.WantTextInput && !io.KeyAlt && ImGui::IsKeyPressed(ImGuiKey_Escape, false))
		AskReplayStop(playback.session);
	const float alpha = sf4e::ui::ShortcutHintAlpha(hint.Left(acts, GetTickCount64() / 1000.0));
	if (alpha <= 0) return;
	const std::string text = std::string("View / Esc: ") + sf4e::loc::T("room.stop_watching");
	sf4e::ui::DrawPassiveHint("Ember replay stop", text.c_str(), 44, alpha);
}

// Ember's match HUD over a room's fight, as SF4 Ember draws it (the library's MatchStripOf and DrawMatchLayer): the
// players' names and marks, the score and the link while Ember's menu is hidden and the player shows the HUD, laid out
// around SFxT's battle HUD (SfxtProduct's ember::BattleHud: the split layout's plates cover the game's PLAYER1 and PLAYER2
// labels); with the menu open, only what explains a stalled or ending fight. Returns where the strip's panel is whenever the player shows the HUD
// (not valid otherwise), which fight chat keeps off, as SF4's overlay seats it.
sf4e::ui::MatchStripBox DrawMatchHud(const facade::PresentationSnapshot& frame, bool shellShown)
{
	const auto& preferences = frame.runtime->preferences;
	// A replay plays on the room's battle: its recorded sides' names on the caption plates, without the link's stats.
	if (const auto* session = RoomBattles().Playback().ActiveSession()) {
		if (!shellShown && preferences.showMatchHud && (!session->names[0].empty() || !session->names[1].empty())) {
			sf4e::ui::ExportCaptionView caption;
			caption.names[0] = session->names[0];
			caption.names[1] = session->names[1];
			caption.nameOffset = preferences.matchHudNameOffset;
			sf4e::ui::DrawExportCaption(caption);
		}
		return {};
	}
	if (!frame.ggpoSessionActive) return {};
	const sf4e::ui::MatchStripView strip = sf4e::MatchStripOf(frame.netplay, preferences);
	const bool passive = !shellShown;
	sf4e::ui::DrawMatchLayer(strip, passive, preferences.showMatchHud);
	return preferences.showMatchHud ? sf4e::ui::MatchStripGeometry(strip).panel : sf4e::ui::MatchStripBox{};
}

// The game's own pictures behind the shell's pages (ui/MenuBackdrop.hxx, SfxtBackdrop.hxx), as SF4 Ember's overlay places
// them: only with the shell over the game's main menu and nothing played, watched or replayed. Before the shell draws.
void FollowBackdrop(Shell& shell, const Snapshot& snapshot)
{
	sf4e::backdrop::Surface surface;
	surface.shellShown = shell.presentation.Visible();
	surface.mainMenu = snapshot.menuContext == input::MenuContext::MainMenu;
	surface.fighting = sf4e::netplay::Fighting(snapshot.session.match) || shell.frame->ggpoSessionActive;
	surface.watching = snapshot.watchedGame.Active();
	surface.replaying = snapshot.replays.playback.playback;
	sf4e::menu_backdrop::Frame(surface, snapshot.preferences.backdropMode, shell.host.Shell().Navigation().Screen(), sf4e::ui::MenuArt());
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
	// Who F10 is for: Ember's menu where it is available, else Training's layer (in a room's Training the lab's way back to
	// the room), else the game. In the game's editor (the shell away) it is Ember's way back: the editor is left as the
	// game's Back leaves it.
	const sf4e::ui::F10Owner f10 = presentation.Available() ? sf4e::ui::F10Owner::Menu :
		traininglayer::OwnsF10(snapshot) ? sf4e::ui::F10Owner::RoomTraining : sf4e::ui::F10Owner::Game;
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
	FollowBackdrop(shell, snapshot);
	const sf4e::ui::MatchStripBox strip = DrawMatchHud(*shell.frame, presentation.Visible());
	const sf4e::ui::FightChatSeat seat = fightchat::Seat(snapshot, presentation.Visible(), strip);
	// A quick line is for its moment: one asked while the shell is shown is dropped, not sent once it hides.
	const unsigned quickLines = fightchat::TakeQuickLines();
	if (presentation.Visible()) {
		if (const char* close = shell.host.Draw(snapshot, shell.frame->netplay, shell.navigation, shell.game, {}, seat))
			presentation.Close(close);
	} else {
		shell.host.Background(snapshot, shell.game, quickLines, seat);
		DrawOpenHint(snapshot, presentation);
		FollowReplayStop(snapshot.replays.playback);
	}
	const bool trainingHolds = traininglayer::Draw(snapshot, presentation.Visible(), shell.host.Shell().UnreadChat(), overlay::GameWindowFocused());
	s_menuPads.Publish(presentation.Visible(), shell.openRequest);
	if (presentation.Visible() != shell.wasShown) {
		shell.wasShown = presentation.Visible();
		sfxt::Log("shell: %s (%s), room %s, match %s", shell.wasShown ? "shown" : "hidden", presentation.Why(),
			input::RoomStateName(snapshot.session.room), input::MatchStateName(snapshot.session.match));
	}
	// The lab's controls take the mouse and the keys as Ember's menu does.
	return {presentation.Visible() || trainingHolds, f10};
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
	std::optional<unsigned> xinput;
	if (device.type == input::PadXInput) {
		xinput = pad.physical;
		static input::StartPress start;
		const bool allowed = input::ControllerOpensMenu(snapshot->menuContext) && snapshot->inputCapture == input::Capture::Idle;
		if (start.Update(allowed, pad.physical) && (overlay::GameWindowFocused() || s_menuPads.StartOpens()))
			s_menuPads.Request(sf4e::ui::MenuPads::Kind::Controls);
		// A fresh View over a replay whose session plays is Stop watching's (FollowReplayStop), while Ember's menu does
		// not hold the pad.
		static bool viewHeld = false;
		const bool view = (pad.physical & input::xinput::View) != 0;
		if (view && !viewHeld && !s_menuPads.Holds() && StopActs(snapshot->replays.playback))
			AskReplayStop(snapshot->replays.playback.session);
		viewHeld = view;
	}
	const bool trainingHolds = traininglayer::PadUpdate(*snapshot, xinput, s_menuPads.Holds(), overlay::GameWindowFocused());
	return s_menuPads.Holds() || chatHolds || trainingHolds || NativeMenuLocked(*snapshot);
}

bool TakeMainMenuItem(int item)
{
	sfxt::Log("shell: the game's main menu item %d opens Online play", item);
	s_menuPads.Request(sf4e::ui::MenuPads::Kind::Play);
	return true;
}

namespace {

// Every window message before Ember's menus see it (`free`: the window has the focus and nothing of Ember's holds its
// keys): Training's layer (go now's Enter on a call), then fight chat's keys. As SF4 Ember's overlay decides them, in that
// order.
bool TakesMessage(UINT message, WPARAM w, LPARAM l, bool free)
{
	if (EmberRuntimeRunning() && traininglayer::TakeMessage(message, w, l, free)) return true;
	return fightchat::TakeMessage(message, w, l, free);
}

// The window lost the focus or the display is reset: fight chat lets its keys go, and the next Enter is a fresh one.
void Released()
{
	fightchat::Release();
	traininglayer::Release();
}

// Kept from the game: a key press at a main menu a room locks, as its pads are (a release still reaches it), and Esc,
// pressed and released, while a replay's Stop watching acts on it (FollowReplayStop).
bool TakesKey(unsigned message, unsigned key)
{
	if (!EmberRuntimeRunning()) return false;
	const auto snapshot = facade::GetRuntimeSnapshotShared();
	if (!snapshot) return false;
	if (key == VK_ESCAPE && StopActs(snapshot->replays.playback)) return true;
	return message == WM_KEYDOWN && NativeMenuLocked(*snapshot);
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
