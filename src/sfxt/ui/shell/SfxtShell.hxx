#pragma once
// SFXT-SHELL (BUILD_PLAN "SFXT-SHELL", ROOM_CONNECT_UX §5.3): SFxT's own Online play interface, on SF4 Ember's V2 kit in
// SFxT's red, in place of SF4 Ember's ApplicationShell while SFXT_SHELL=sfxt (RoomOverlay.cxx). Online play, Create,
// Join, Public rooms, the room board and its table options, Settings: drawn from the room (room::State), the bridge's
// facts and the sidecar's flow facts (BoardView.hxx), the presses carried as room asks (room::Client) and as the native
// room's lifecycle (ember::Online::Lifecycle), whose effects the caller carries out. Nothing here touches the netcode
// side: RoomLink.cxx pumps the room the same whichever shell draws.
#include "Screens.hxx"

#include <ui/GameMenu.hxx>

#include <string>
#include <vector>

namespace sfxt::shell {

// A view's tone on the kit's palette.
inline sf4e::ui::Tone KitTone(Tone tone) {
	switch (tone) {
	case Tone::Success: return sf4e::ui::Tone::Success;
	case Tone::Pending: return sf4e::ui::Tone::Pending;
	case Tone::Error: return sf4e::ui::Tone::Error;
	case Tone::Neutral: break;
	}
	return sf4e::ui::Tone::Neutral;
}
inline ImU32 ToneInk(Tone tone) { return ImGui::ColorConvertFloat4ToU32(sf4e::ui::ToneColor(KitTone(tone))); }

class Shell {
public:
	Shell();
	// One frame between ImGui's NewFrame and Render, as Online::Frame's contract: it opens on Online play (the room's
	// board while in one); Back past Online play closes Ember's UI (an effect Close) and the next frame opens it again.
	// `input` false (the curtain while FLOW walks the game's menus): the screens draw and nothing pressed is carried.
	std::vector<native::Effect> Frame(ember::Online& online, const native::Inputs& in, const StageFacts& facts, bool input);
	// The lab's walk and pushes.
	sf4e::ui::MenuNavigation& Navigation() { return menu_.navigation; }
	// Settings on the tab `id` (kSettingsTabs), for the lab's settings states.
	void ShowTab(const std::string& id);

private:
	using Effects = std::vector<native::Effect>;
	// The room appeared: its board; it went: Online play.
	void SyncScreen(const Model& m);
	// Each frame's dressing back to none before a screen sets its own.
	void Undress();
	// Back past Online play: Ember's UI closes. True when `action` was that.
	bool Closed(const Model& m, const sf4e::ui::MenuAction& action, Effects& out);
	// The native room's action, and what it said when it did nothing (Join's status line).
	void Lifecycle(const Model& m, const ui::NativeAction& action, Effects& out);

	// The screens, each in its own file: rows, Draw, and what the action asks.
	void OnlineScreen(const Model& m, bool input, Effects& out);
	void CreateScreen(const Model& m, bool input, Effects& out);
	void JoinScreen(const Model& m, bool input, Effects& out);
	void PublicRoomsScreen(const Model& m, bool input, Effects& out);
	void BoardScreen(const Model& m, bool input, Effects& out);
	void OptionsScreen(const Model& m, bool input, Effects& out);
	void SettingsScreen(const Model& m, bool input, Effects& out);
	// The board's body: banners, members, the line or the teams, the match strip, the actions.
	void DrawBoard(const Board& board, const std::vector<sf4e::ui::MenuEntry>& rows, sf4e::ui::MenuNavigation& nav,
	               sf4e::ui::MenuAction& action, const sf4e::ui::MenuVisualFeedback& feedback);
	// The player's settings changed: kept, and the sidecar's save queued.
	static void Save(const Model& m, const sf4e::netplay::PlayerPreferences& p);

	sf4e::ui::GameMenu menu_;
	// The screen drawn last frame: a screen opening starts its own state (Create's draft, Join's prefill, the list).
	std::string lastScreen_;
	// Create's draft, and whether it lists the room.
	room::Rules draft_;
	bool wantPublic_ = false;
	// Join's box, filled with the last room once each time Join opens.
	std::string joinDraft_;
	JoinOutcome joinOutcome_;
	// What the native room said when an action did nothing ("Copy a room code first"), until the next one.
	std::string notice_;
	// The board's "copied" notice ends at this ImGui time (0: none): an acknowledgement, not an error, so it must not
	// hide the board's live status for the room's life as the other screens' notices rightly do until the next action.
	double copiedUntil_ = 0;
	// The board's focus last frame (a focus that just changed scrolls into view).
	std::string boardFocus_;
	int settingsTab_ = 0;
	// The next frame opens on Online play (the first, and the first after Ember's UI closed); a room seen last frame.
	bool reopen_ = true, hadRoom_ = false;
	// This machine's delay choice went to the room it is in (once per room, as SF4 Ember's Ready carries it).
	bool delaySent_ = false;
};

} // namespace sfxt::shell
