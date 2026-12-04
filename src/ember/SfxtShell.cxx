// Ember's shell over SFxT (SfxtShell.hxx).
#include "ember/SfxtShell.hxx"

#include "ember/EmberHost.hxx"
#include "ember/SfxtCostumes.hxx"
#include "ember/SfxtGame.hxx"
#include "ember/SfxtOverlay.hxx"
#include "ember/SfxtPads.hxx"
#include "ember/SfxtSelectionScreen.hxx"
#include "sfxt/Sfxt.hxx"

#include "common/MenuInputCapture.hxx"
#include "common/NativeMenuLock.hxx"
#include "common/PadKind.hxx"
#include "sf4e/sf4e__FightChat.hxx"
#include "sf4e/sf4e__NetplayFacade.hxx"
#include "sf4e/sf4e__ShellHost.hxx"
#include "ui/ControllerNavigation.hxx"
#include "ui/GameMenu.hxx"
#include "ui/OverlayPresentation.hxx"
#include "ui/PassiveHint.hxx"
#include "ui/Theme.hxx"

#include <imgui.h>

#include <memory>
#include <string>

namespace sfxte {

namespace {

namespace facade = sf4e::NetplayFacade;
namespace input = sf4e::input;
using Snapshot = facade::RuntimeSnapshot;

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
// Ready's pick and the pick screen) is the picker's (SfxtSelectionScreen.hxx), which a later package replaces whole; the
// shell adds only what is not the pick's: the build, and Ready at the main menu alone.
class SfxtShellGame final : public ember::ShellGame {
public:
	void FillView(const RuntimeSnapshot& snapshot, sf4e::ui::ShellView& view) override
	{
		view.canReady = view.canReady && snapshot.atMainMenu;
		view.build = *ReadBuildId();
		picker_.FillView(snapshot, view);
	}
	bool StepSelection(const sf4e::ui::SelectionStep& step, const RuntimeSnapshot& snapshot) override
	{
		return picker_.Step(step, snapshot);
	}
	// Training is not offered (Capabilities::training is off): never asked.
	void StartTraining(const RuntimeSnapshot&) override {}
	void AddPick(sf4e::commands::Ready& ready) override { picker_.AddPick(ready); }
	void DrawSelection(bool dummy, const RuntimeSnapshot& snapshot) override { picker_.Draw(dummy, snapshot); }
	// Every overlay frame: the runtime's Random roll into the pick (SfxtPicker::FollowRandom).
	void FollowRandom(const RuntimeSnapshot& snapshot) { picker_.FollowRandom(snapshot); }

private:
	SfxtPicker picker_;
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

// Where fight chat finds a room's fight this frame (the library's FIGHT_CHAT.md): every room match is fought by this PC, and
// SFxT draws no match strip for chat to keep off.
sf4e::ui::FightChatSeat FightChatSeatOf(const Snapshot& snapshot, const sf4e::ui::OverlayPresentation& presentation)
{
	sf4e::ui::FightChatSeat seat;
	seat.fighting = seat.fighter = sf4e::netplay::Fighting(snapshot.session.match);
	seat.clear = !presentation.Visible();
	seat.focused = overlay::GameWindowFocused();
	seat.open = sf4e::overlay::FightChat().Box().Open();
	return seat;
}

// The line a fight's netplay has for its player (a notice, a stalled or failing link), over the fight, as the match HUD's
// state line (ui/MatchHud): SFxT draws no strip of its own, so the line stands alone; with the shell open, only what
// explains a stalled or ending fight.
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

// Inside ImGui's frame: the shell shown, or its hidden work.
overlay::OverlayUi::Shown Draw()
{
	Shell& shell = TheShell();
	if (!shell.frame) return {};
	const Snapshot& snapshot = *shell.frame->runtime;
	auto& presentation = shell.presentation;
	// F10 in the game's editor (the shell away) is Ember's way back: the editor is left as the game's Back leaves it.
	if (ImGui::IsKeyPressed(ImGuiKey_F10, false)) costumes::PlayerInEditor() ? costumes::LeaveEditor() : presentation.Toggle("F10");
	sf4e::ui::SetMenuInput({shell.navigation.Buttons(), ImGui::GetTime()});
	// The runtime fills the sample only while the pad can drive the menu; a frame it did not fill leaves the prompts.
	if (snapshot.menuController.deviceType >= 0)
		sf4e::ui::SetMenuGlyphs(snapshot.menuController.deviceType, snapshot.menuController.menu, snapshot.promptBrand);
	if (presentation.Reopened()) shell.host.Shell().ShowPlay();
	shell.game.FollowRandom(snapshot);
	if (shell.frame->ggpoSessionActive) DrawFightNotice(shell.frame->netplay, presentation.Visible());
	const sf4e::ui::FightChatSeat seat = FightChatSeatOf(snapshot, presentation);
	// A quick line is for its moment: one asked while the shell is shown is dropped, not sent once it hides.
	const unsigned quickLines = sf4e::overlay::FightChat().TakeQuickLines();
	if (presentation.Visible()) {
		if (const char* close = shell.host.Draw(snapshot, shell.frame->netplay, shell.navigation, shell.game, {}, seat))
			presentation.Close(close);
	} else {
		shell.host.Background(snapshot, shell.game, quickLines, seat);
		DrawOpenHint(snapshot, presentation);
	}
	s_menuPads.Publish(presentation.Visible(), shell.openRequest);
	if (presentation.Visible() != shell.wasShown) {
		shell.wasShown = presentation.Visible();
		sfxt::Log("shell: %s (%s), room %s, match %s", shell.wasShown ? "shown" : "hidden", presentation.Why(),
			input::RoomStateName(snapshot.session.room), input::MatchStateName(snapshot.session.match));
	}
	return {presentation.Visible(), presentation.Available() ? sf4e::ui::F10Owner::Menu : sf4e::ui::F10Owner::Game};
}

} // namespace

// The game's pad update, before its menus read the pads (game/MenuPadHold): Start on the menu's pad asks for the shell,
// and the pads are held while the shell holds them, fight chat holds them (below) or the game's menu is locked. Start
// reads as the menus' confirm too, so the press that asks for the shell is held in this very update (MenuPads holds from
// the request on).
//
// Fight chat in a room's fight: its quick lines are live (F1 to F4 on the window's keys, the chord of View and a direction
// on the pad), and the pads are held while its message box is open (no typed key moves the fighter: the keyboard is one
// of the pad manager's devices, and a fight's own input is read from them) and while the chord is held (SFV Ember holds
// the chord's directions alone; the game's pad entries are held whole here).
bool HoldsMenuPads()
{
	if (!EmberRuntimeRunning()) return false;
	const auto snapshot = facade::GetRuntimeSnapshotShared();
	const bool fighting = sf4e::netplay::Fighting(snapshot->session.match);
	s_menuPads.Place(snapshot->menuContext, fighting);
	auto& chat = sf4e::overlay::FightChat();
	const bool boxOpen = chat.Box().Open();
	const input::Device& device = snapshot->inputDevice;
	const pads::Pad pad = device.type == input::PadXInput ? pads::Read(device.index) : pads::Pad{};
	const input::QuickChatSample chord = chat.SamplePad(fighting && snapshot->preferences.fightChat.QuickLinesOn(),
		s_menuPads.Holds() || boxOpen, pad.directions | pad.physical);
	if (device.type == input::PadXInput) {
		static input::StartPress start;
		const bool allowed = input::ControllerOpensMenu(snapshot->menuContext) && snapshot->inputCapture == input::Capture::Idle;
		if (start.Update(allowed, pad.physical) && (overlay::GameWindowFocused() || s_menuPads.StartOpens()))
			s_menuPads.Request(sf4e::ui::MenuPads::Kind::Controls);
	}
	return s_menuPads.Holds() || boxOpen || chord.native || NativeMenuLocked(*snapshot);
}

bool TakeMainMenuItem(int item)
{
	sfxt::Log("shell: the game's main menu item %d opens Online play", item);
	s_menuPads.Request(sf4e::ui::MenuPads::Kind::Play);
	return true;
}

namespace {

// A key press at a main menu a room locks is kept from the game, as its pads are; a release still reaches it.
bool TakesKey(unsigned message, unsigned)
{
	if (message != WM_KEYDOWN || !EmberRuntimeRunning()) return false;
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

overlay::OverlayUi ShellUi()
{
	overlay::OverlayUi ui;
	ui.beginFrame = BeginFrame;
	ui.draw = Draw;
	ui.takesKey = TakesKey;
	ui.interfaceScale = InterfaceScale;
	return ui;
}

} // namespace sfxte
