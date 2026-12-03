// Settings (ROOM_CONNECT_UX §5.2, §5.3.7): SF4 Ember's kit-level settings under one screen, saved in the same
// ember-settings.json (SETTINGS) with no schema change. The pad-capture rows stay out: SFxT reads its pads itself and
// keeps its own button config, and no pad is fed to Ember's menus here.
#include "SfxtShell.hxx"
#include "../EmberSettings.hxx"

#include <common/InputDelay.hxx>
#include <common/Localization.hxx>
#include <ui/ButtonPromptSetting.hxx>

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

namespace sfxt::shell {
namespace kit = sf4e::ui;
using sf4e::netplay::PlayerPreferences;
using sf4e::netplay::SpeechPreferences;

namespace {

std::string OnOff(bool on) { return sf4e::loc::T(on ? "common.on" : "common.off"); }

// NAME: the game's sign-in name and the room's are printable ASCII without the spaces around it (BUILD_PLAN I1,
// room::CleanName), so Settings keeps the name that way and takes no other byte: a name with accents would show cut.
// Empty when the name cannot be used.
std::string AsciiName(const std::string& name) {
	if (!std::all_of(name.begin(), name.end(), [](unsigned char c) { return c >= 32 && c < 127; })) return {};
	const std::size_t first = name.find_first_not_of(' ');
	return first == std::string::npos ? std::string() : name.substr(first, name.find_last_not_of(' ') - first + 1);
}

std::string ScaleText(float scale) {
	char text[16];
	std::snprintf(text, sizeof text, "%.2fx", scale);
	return text;
}

} // namespace

std::vector<kit::MenuEntry> SpeechSettingsRows(const SpeechPreferences& speech, bool canEdit) {
	using sf4e::loc::T;
	const bool speaking = canEdit && speech.enabled;
	const std::string remind = speech.remind == SpeechPreferences::Auto ? std::string(T("speech.remind_auto")) : OnOff(speech.remind == SpeechPreferences::Always);
	return {kit::Value("speech", T("speech.setting"), OnOff(speech.enabled), T("speech.setting_detail"), canEdit),
	        kit::Value("speech-rate", T("speech.rate"), std::to_string(speech.rate), T("speech.rate_detail"), speaking),
	        kit::Value("speech-volume", T("speech.volume"), std::to_string(speech.volume) + "%", T("speech.volume_detail"), speaking),
	        kit::Value("speech-details", T("speech.details"), OnOff(speech.details), T("speech.details_detail"), speaking),
	        kit::Value("speech-hints", T("speech.hints"), OnOff(speech.hints), T("speech.hints_detail"), speaking),
	        kit::Value("speech-position", T("speech.read_position"), OnOff(speech.position), T("speech.read_position_detail"), speaking),
	        kit::Value("speech-remind", T("speech.remind"), remind, T("speech.remind_detail"), speaking),
	        kit::Value("speech-tick", T("speech.tick"), OnOff(speech.tick), T("speech.tick_detail"), speaking),
	        kit::Value("speech-chime", T("speech.chime"), OnOff(speech.chime), T("speech.chime_detail"), speaking),
	        kit::Value("speech-chime-volume", T("speech.chime_volume"), std::to_string(speech.chimeVolume) + "%", T("speech.chime_volume_detail"),
	                   speaking && speech.chime)};
}

std::vector<kit::MenuEntry> SettingsRows(int tab, const PlayerPreferences& p, bool inRoom) {
	std::vector<kit::MenuEntry> rows;
	if (tab == 0) {
		// The room's limit (room::CleanName), not SF4 Ember's 31.
		auto name = kit::TextRow("name", "Player name", p.displayName, room::kMaxNameBytes, !inRoom);
		name.detail = inRoom ? "Leave the room to change it: the room keeps the name you joined with."
		                     : "The name the others see: in rooms at once, in the game's own screens from its next start.";
		rows.push_back(std::move(name));
		rows.push_back(kit::Value("button-prompts", "Button prompts", kit::ButtonPromptValue(p.buttonPrompts), "Which buttons Ember's menus show."));
		rows.push_back(kit::InfoRow("controllers", "Controllers", "The game's",
		                            "The game reads your pads and keeps its own button config (its Options); Ember's menus follow its menu buttons."));
		// SF4 Ember's row and words (ControllersScreen): the sidecar reads it once, at the game's start (Instance.hxx).
		rows.push_back(kit::Value("faster-display", sf4e::loc::T("player.faster_display"), OnOff(p.fasterDisplay), sf4e::loc::T("player.faster_display_detail")));
		for (kit::MenuEntry& e : SpeechSettingsRows(p.speech, true)) rows.push_back(std::move(e));
	} else if (tab == 1) {
		const std::string delay = p.autoInputDelay ? "Auto" : std::to_string(p.inputDelay) + (p.inputDelay == 1 ? " frame" : " frames");
		rows.push_back(kit::Value("delay", "Input delay", delay,
		                          p.autoInputDelay ? kit::AutoDelayDetail(p.autoDelayStyle)
		                                           : "Frames added to your own inputs in every room's match; Auto sits before the smallest."));
		rows.push_back(kit::Value("auto-style", "Auto style", kit::AutoDelayStyleName(p.autoDelayStyle), kit::AutoDelayDetail(p.autoDelayStyle), p.autoInputDelay));
		rows.push_back(kit::Value("room-public", "Create public rooms", OnOff(p.roomPublic), "Create opens a public room unless you choose Private there."));
	} else {
		rows.push_back(kit::Value("scale", "Interface size", ScaleText(p.interfaceScale), "The size of Ember's screens over the game."));
	}
	return rows;
}

bool AdjustSettings(PlayerPreferences& p, const std::string& id, int delta) {
	auto& speech = p.speech;
	const auto step = [&](int& value, int least, int most, int by) { value = (std::max)(least, (std::min)(most, value + by * delta)); };
	if (id == "delay") {
		// Auto sits before the smallest delay (ApplicationShell's delay row).
		const int next = sf4e::StepInputDelay(p.autoInputDelay, p.inputDelay, delta);
		p.autoInputDelay = next == sf4e::AutoInputDelayChoice;
		if (!p.autoInputDelay) p.inputDelay = next;
	} else if (id == "auto-style") step(p.autoDelayStyle, 0, sf4e::AutoDelayStyles - 1, 1);
	else if (id == "button-prompts") kit::Step(p.buttonPrompts, {0, 1, 2, 3}, delta);
	else if (id == "room-public") p.roomPublic = delta > 0;
	else if (id == "faster-display") p.fasterDisplay = delta > 0;
	else if (id == "scale") p.interfaceScale = (std::max)(1.f, (std::min)(1.5f, p.interfaceScale + .05f * delta));
	else if (id == "speech") speech.enabled = delta > 0;
	else if (id == "speech-rate") step(speech.rate, -10, 10, 1);
	else if (id == "speech-volume") step(speech.volume, 10, 100, 10);
	else if (id == "speech-details") speech.details = delta > 0;
	else if (id == "speech-hints") speech.hints = delta > 0;
	else if (id == "speech-position") speech.position = delta > 0;
	else if (id == "speech-remind") step(speech.remind, SpeechPreferences::Auto, SpeechPreferences::Never, 1);
	else if (id == "speech-tick") speech.tick = delta > 0;
	else if (id == "speech-chime") speech.chime = delta > 0;
	else if (id == "speech-chime-volume") step(speech.chimeVolume, 10, 100, 10);
	else return false;
	return true;
}

void Shell::SettingsScreen(const Model& m, bool input, Effects& out) {
	const PlayerPreferences& p = m.online.Preferences();
	settingsTab_ = (std::max)(0, (std::min)(kSettingsTabCount - 1, settingsTab_));
	for (const auto& t : kSettingsTabs) menu_.tabs.push_back({t.first, t.second});
	menu_.tab = settingsTab_;
	menu_.eyebrow = std::string("Settings \xC2\xB7 ") + kSettingsTabs[settingsTab_].second;
	const std::vector<kit::MenuEntry> rows = SettingsRows(settingsTab_, p, m.InRoom());
	kit::NoteUserText(p.displayName);
	const kit::MenuAction a = menu_.Draw("Settings", rows, notice_.c_str(), {}, 1, {}, {}, false, 100, notice_.empty() ? kit::Tone::Neutral : kit::Tone::Error);
	if (!input || Closed(m, a, out)) return;
	if (a.kind == kit::MenuAction::Shortcut) {
		ShowTab(a.id);
		return;
	}
	PlayerPreferences next = p;
	if (a.kind == kit::MenuAction::TextAccepted && a.id == "name") next.displayName = AsciiName(a.text);
	else if (a.kind != kit::MenuAction::Adjust || !AdjustSettings(next, a.id, a.delta)) return;
	if (!next.Valid()) {   // an empty name too (AsciiName refused it)
		notice_ = a.id == "name" ? "That name cannot be used: plain letters, digits and symbols (no accents), one at least." : "That value cannot be used.";
		return;
	}
	notice_.clear();
	Save(m, next);
	// The delay row is the room's delay row too: a member's choice goes to its room at once, ready kept.
	if (a.id != "delay") return;
	if (const room::Member* me = m.DelayMember()) m.client->SetReady(me->ready, ember::settings::RoomDelay(next));
}

} // namespace sfxt::shell
