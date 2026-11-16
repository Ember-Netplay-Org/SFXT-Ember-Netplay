// SFxT's own Online play interface (SfxtShell.hxx): the frame, the screen it shows, and Online play itself.
#include "SfxtShell.hxx"
#include "../EmberSettings.hxx"

#include <ui/Theme.hxx>
#include <ui/V2.hxx>

#include <imgui.h>

#include <string>

namespace sfxt::shell {
namespace kit = sf4e::ui;
namespace v2 = sf4e::ui::v2;

bool Model::InRoom() const {
	if (!client) return false;
	return state || (nv.phase == ui::NativePhase::InRoom && (nv.hub || client->HostSilent()));
}

const room::Member* Model::DelayMember() const {
	if (!client || !state) return nullptr;
	const bool fights = state->phase == room::Phase::Playing && state->match && state->match->Fights(self);
	return fights ? nullptr : state->Find(self);
}

std::vector<kit::MenuEntry> OnlineRows(const native::Inputs& in, bool inRoom) {
	const std::string blocked = EntryBlocker(in);
	const bool open = blocked.empty() && !inRoom;
	const std::string closed = !blocked.empty() ? blocked : "You are in a room: leave it first.";
	std::vector<kit::MenuEntry> rows;
	if (inRoom) rows.push_back(kit::Row(kRoom, "Your room", "Back to the room you are in."));
	rows.push_back(kit::Row(kCreate, "Create", open ? "Open a room of your own: 1v1 with a line, or 2v2 teams; private or public." : closed, open));
	rows.push_back(kit::Row(kJoin, "Join", open ? "Join a room by the code its host shares." : closed, open));
	rows.push_back(kit::Row(kPublic, "Public rooms", open ? "The rooms their hosts list. Pick one to join it." : closed, open));
	rows.push_back(kit::Row(kSettings, "Settings", "Your name, input delay, button prompts, speech and the interface size."));
	return rows;
}

Shell::Shell() {
	menu_.navigation = kit::MenuNavigation(kOnline);
	menu_.rootName = "Online play";
	menu_.exitName = "Game";
}

void Shell::ShowTab(const std::string& id) {
	for (int i = 0; i < kSettingsTabCount; ++i)
		if (id == kSettingsTabs[i].first) settingsTab_ = i;
}

void Shell::Save(const Model& m, const sf4e::netplay::PlayerPreferences& p) {
	m.online.SetPreferences(p);
	m.online.NoteSettingsChanged();
}

void Shell::Undress() {
	menu_.eyebrow.clear();
	menu_.headerChips.clear();
	menu_.tabs.clear();
	menu_.tab = -1;
	menu_.shortcutHints.clear();
	menu_.footerNote.clear();
	menu_.backHint.clear();
	menu_.backInert = false;
	menu_.ownsBack = false;
	menu_.typesText = false;
	menu_.listWidth = 0;
	menu_.paneWidth = 0;
	menu_.customDetail = false;
}

void Shell::SyncScreen(const Model& m) {
	auto& nav = menu_.navigation;
	const bool inRoom = m.InRoom();
	if (reopen_ || (inRoom && !hadRoom_)) {
		nav.Home();
		if (inRoom) nav.Push(kRoom);
	} else if (!inRoom && (nav.Screen() == kRoom || nav.Screen() == kRoomOptions)) {
		nav.Home();
	}
	reopen_ = false;
	hadRoom_ = inRoom;
	if (!m.client) delaySent_ = false;
}

bool Shell::Closed(const Model& m, const kit::MenuAction& action, Effects& out) {
	if (action.kind != kit::MenuAction::Close) return false;
	Lifecycle(m, {ui::NativeAction::Kind::Close}, out);
	menu_.navigation.Home();
	reopen_ = true;
	return true;
}

void Shell::Lifecycle(const Model& m, const ui::NativeAction& action, Effects& out) {
	const native::Effect e = m.online.Lifecycle(action, m.in);
	const bool opens = action.kind == ui::NativeAction::Kind::Host || action.kind == ui::NativeAction::Kind::Join;
	if (e.kind != native::Effect::Kind::None) {
		notice_.clear();
		out.push_back(e);
	} else if (opens) {
		notice_ = !m.in.blocked.empty() ? m.in.blocked : m.online.NativeView(m.in).status;
	}
}

std::vector<native::Effect> Shell::Frame(ember::Online& online, const native::Inputs& in, const StageFacts& facts, bool input) {
	Effects out;
	// Immediate mode, as the kit is: the model, the board and its rows are built again each frame (overlay thread only,
	// nothing in a simulated frame); no cache, so no key to miss an input.
	room::Client* client = online.Client();
	const Model m{online, in, facts, client, client ? client->Room() : nullptr, client ? client->Self() : room::kNoMember, online.NativeView(in)};
	kit::SetMenuSpeech(online.Preferences().speech);
	SyncScreen(m);

	const ImGuiViewport* vp = ImGui::GetMainViewport();
	ImGui::SetNextWindowPos(vp->Pos);
	ImGui::SetNextWindowSize(vp->Size);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(v2::SideMargin(vp->Size.x, kit::Scale()), 16 * kit::Scale()));
	ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
	ImGui::Begin("SFxT Ember###SfxtShell", nullptr,
	             ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar |
	                 ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoNavInputs);
	ImGui::PopStyleVar(2);
	Undress();
	const std::string screen = menu_.navigation.Screen();
	if (screen != lastScreen_) notice_.clear();
	if (screen == kCreate) CreateScreen(m, input, out);
	else if (screen == kJoin) JoinScreen(m, input, out);
	else if (screen == kPublic) PublicRoomsScreen(m, input, out);
	else if (screen == kRoom) BoardScreen(m, input, out);
	else if (screen == kRoomOptions) OptionsScreen(m, input, out);
	else if (screen == kSettings) SettingsScreen(m, input, out);
	else OnlineScreen(m, input, out);
	lastScreen_ = screen;
	ImGui::End();
	return out;
}

void Shell::OnlineScreen(const Model& m, bool input, Effects& out) {
	const bool inRoom = m.InRoom();
	const std::vector<kit::MenuEntry> rows = OnlineRows(m.in, inRoom);
	const auto& p = m.online.Preferences();
	std::string status;
	kit::Tone tone = kit::Tone::Neutral;
	if (!m.client && !m.online.ClosedWhy().empty()) {
		status = "The last room ended: " + m.online.ClosedWhy() + ".";
		tone = kit::Tone::Error;
	} else if (!m.in.warning.empty()) {
		status = m.in.warning;
		tone = kit::Tone::Pending;
	}
	// The facts pane: who this player is to the others, this game's room version, the bridge, the delay it readies with.
	const kit::GameMenu::Detail facts = [&](const std::string&) {
		ImGui::Dummy(ImVec2(0, 8 * kit::Scale()));
		kit::NoteUserText(p.displayName);
		v2::Fact("Player", p.displayName);
		v2::Fact("Version", m.in.version.empty() ? "unknown" : m.in.version);
		v2::Fact("Connection", m.in.netStatus.empty() ? "idle" : m.in.netStatus + " (Iroh relays)");
		const ImVec2 at = ImGui::GetCursorScreenPos();
		const float chip = v2::Chip(ImGui::GetWindowDrawList(), at, "Delay " + DelayWord(ember::settings::RoomDelay(p)), v2::Colors().accentLight);
		ImGui::Dummy(ImVec2(chip, v2::ChipFont() + 8 * kit::Scale()));
	};
	menu_.eyebrow = "SFxT Ember";
	const kit::MenuAction a = menu_.Draw("Online play", rows, status.c_str(), facts, 1, {}, {}, false, 100, tone);
	if (!input || Closed(m, a, out) || a.kind != kit::MenuAction::Activate) return;
	menu_.navigation.Push(a.id);
}

} // namespace sfxt::shell
