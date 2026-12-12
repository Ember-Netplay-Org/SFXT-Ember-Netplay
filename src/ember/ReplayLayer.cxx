// SFxT's replay overlay. The shell, pad samples and playback all run on the game thread.
#include "ember/SfxtReplays.hxx"
#include "ember/RoomBattle.hxx"
#include "ember/SfxtOverlay.hxx"
#include "ember/SfxtPads.hxx"
#include "ember/SfxtTrainingBattle.hxx"
#include "sf4e/sf4e__NetplayFacade.hxx"

#include "common/Localization.hxx"
#include "ui/PassiveHint.hxx"
#include "ui/ReplayPlaybackHud.hxx"
#include "ui/ReplaysView.hxx"
#include "ui/Theme.hxx"

#include <imgui.h>
#include <array>
#include <cmath>

namespace sfxte {
namespace {
namespace rt = sf4e::replaytransport;
namespace pad = sf4e::input::xinput;
namespace ui = sf4e::ui;
namespace colors = ui::palette;
using rt::Command;

// Entering Replay controls never exits the fight. Return always has initial focus, and leaving
// requires a separate press on Stop watching. Back cancels without changing the previous cadence.
enum class Row { Return, Speed, Inputs, Meter, Restart, Stop, Count };
struct Menu {
	int selected = 0;
	void Activate(Row row, ReplayPlayback& playback, rt::Device device)
	{
		auto& controls = playback.Controls();
		switch (row) {
		case Row::Return: controls.ToggleMenu(); break;
		case Row::Speed: controls.Apply(Command::CycleSpeed, device); break;
		case Row::Inputs: controls.Apply(Command::Inputs, device); break;
		case Row::Meter: controls.Apply(Command::Meter, device); break;
		case Row::Restart: controls.Apply(Command::Restart, device); controls.ToggleMenu(); break;
		case Row::Stop: playback.Stop(); break;
		case Row::Count: break;
		}
	}

	void Draw(ReplayPlayback& playback, unsigned down, bool keys)
	{
		const auto& view = playback.Controls().View();
		const auto pressed = [keys](ImGuiKey key) { return keys && ImGui::IsKeyPressed(key, false); };
		const bool canRestart = view.offer.seek && view.FileInputs();
		const bool canSpeed = view.FileInputs();
		const auto enabled = [&](Row row) { return (row != Row::Restart || canRestart) && (row != Row::Speed || canSpeed); };
		constexpr int count = static_cast<int>(Row::Count);
		const int direction = (down & pad::DPadUp) || pressed(ImGuiKey_UpArrow) ? -1 :
		                      (down & pad::DPadDown) || pressed(ImGuiKey_DownArrow) ? 1 : 0;
		if (direction) {
			do { selected = (selected + direction + count) % count; } while (!enabled(static_cast<Row>(selected)));
		}
		const auto* viewport = ImGui::GetMainViewport();
		const float size = ImGui::GetFontSize();
		const float width = (std::min)(viewport->Size.x * .86f, size * 22.f);
		ImGui::SetNextWindowPos(viewport->GetCenter(), ImGuiCond_Always, {.5f, .5f});
		ImGui::SetNextWindowSize({width, 0});
		ImGui::PushStyleColor(ImGuiCol_WindowBg, colors::InkAt(248));
		ImGui::PushStyleColor(ImGuiCol_Header, colors::EmberAt(140));
		ImGui::PushStyleColor(ImGuiCol_HeaderHovered, colors::EmberAt(95));
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {size, .9f * size});
		ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {0, size * .32f});
		ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, size * .4f);
		Row action = Row::Count;
		if (ImGui::Begin("###SFxT replay controls", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
		                 ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav)) {
			char elapsed[16], total[16];
			rt::FormatClock(view.cursor, elapsed);
			rt::FormatClock(view.seek.total, total);
			ImGui::TextUnformatted("Replay controls");
			ImGui::SameLine();
			ImGui::SetCursorPosX(width - size * 10.f);
			ImGui::TextDisabled("%s / %s", elapsed, total);
			ImGui::Separator();
			const auto toggle = [](bool on) { return sf4e::loc::T(on ? "common.on" : "common.off"); };
			const std::array<const char*, count> labels{"Return to replay", "Playback speed", "Show inputs", "Frame meter", "Restart replay", sf4e::loc::T("room.stop_watching")};
			const std::array<const char*, count> values{"", view.divisor == 1 ? "1x" : view.divisor == 2 ? "1/2x" : "1/4x", toggle(view.lanes), toggle(view.meter), "", ""};
			for (int i = 0; i < count; ++i) {
				const auto row = static_cast<Row>(i);
				if (!enabled(row)) continue;
				const float height = size * 1.75f;
				const auto pos = ImGui::GetCursorScreenPos();
				const auto right = pos.x + ImGui::GetContentRegionAvail().x;
				ImGui::PushID(i);
				if (ImGui::Selectable("##row", selected == i, 0, {0, height})) action = row;
				ImGui::PopID();
				auto* draw = ImGui::GetWindowDrawList();
				const float top = pos.y + (height - size) * .5f;
				draw->AddText({pos.x + size * .4f, top}, colors::Ivory, labels[i]);
				draw->AddText({right - ImGui::CalcTextSize(values[i]).x - size * .4f, top}, colors::Ivory, values[i]);
			}
			ImGui::Separator();
			ImGui::TextDisabled("A / Enter   Select      B / Esc   Back");
		}
		ImGui::End();
		ImGui::PopStyleVar(3);
		ImGui::PopStyleColor(3);
		if ((down & pad::A) || pressed(ImGuiKey_Enter)) action = static_cast<Row>(selected);
		if (action != Row::Count) Activate(action, playback, down ? rt::Device::Pad : rt::Device::Keyboard);
	}
};

class ReplayLayer {
public:
	bool Draw(const sf4e::NetplayFacade::RuntimeSnapshot& snapshot, bool shown)
	{
		const auto& replays = snapshot.replays;
		const auto& view = replays.playback;
		if (!view.playback) return false;
		auto& playback = RoomBattles().Playback();
		auto& controls = playback.Controls();
		if (controls.View().session != view.session) return false;
		const bool active = !shown && overlay::GameWindowFocused() && view.armed;
		const auto device = ember::game::Game().input.PadBesideKeyboard();
		const int slot = device ? device->index : -1;
		const auto sample = slot >= 0 ? pads::Read(slot) : pads::Pad{};
		const unsigned word = sample.physical | sample.directions | sample.triggers;
		const bool fresh = session_ != view.session || slot_ != slot || !focused_;
		const unsigned down = !fresh && active ? word & ~held_ : 0;
		if (fresh || !active) pad_.Reset(word);
		if (session_ != view.session) {
			session_ = view.session;
			caption_ = {};
			if (const auto* session = playback.RecordedSession()) {
				caption_.names[0] = session->names[0];
				caption_.names[1] = session->names[1];
			}
		}
		if (!shown && view.armed && snapshot.preferences.showMatchHud && (!caption_.names[0].empty() || !caption_.names[1].empty())) {
			caption_.nameOffset = snapshot.preferences.matchHudNameOffset;
			ui::DrawExportCaption(caption_);
		}
		slot_ = slot;
		focused_ = active;
		held_ = word;
		const bool keys = active && !ImGui::GetIO().WantTextInput && !ImGui::GetIO().KeyAlt;
		const bool back = keys && ImGui::IsKeyPressed(ImGuiKey_Escape, false);
		const bool open = controls.Menu();
		const bool toggle = back || (down & pad::Start) || (open && (down & pad::B)) ||
		                    ((down & pad::View) && view.FileInputs());
		const auto mode = !active || toggle || open ? rt::PadMode::Blocked : rt::PadModeOf(false, view.takeover);
		Command commands[rt::kMostPadCommands];
		const int n = pad_.Sample(word, ImGui::GetTime(), mode, view.offer, commands);
		if (toggle) {
			menu_.selected = 0;
			controls.ToggleMenu();
		} else if (open) {
			if (active) menu_.Draw(playback, down, keys);
		} else if (active) {
			for (int i = 0; i < n; ++i) controls.Apply(commands[i], rt::Device::Pad);
			if (keys) ui::SendReplayKeys(view.offer, [&](Command command) { controls.Apply(command, rt::Device::Keyboard); });
		}
		if (shown || !view.armed) return false;
		if (controls.Menu()) return true;
		ui::ReplayHudView hud;
		feed_.Fill(hud, replays, true, false, GetTickCount64() / 1000.0);
		// The shared direct-stop legend is not our binding: View opens the menu instead.
		hud.offer.stop = false;
		if (hud.lanes) ui::DrawReplayLanes(hud);
		if (hud.meter) DrawReplayMeter();
		ui::DrawReplayStrip(hud);
		if (view.seek.seeking) ui::DrawPassiveHint("Replay seek", "Seeking...", 44);
		else if (hud.stripAlpha > 0) ui::DrawPassiveHint("Replay menu", view.FileInputs() ? "View / Esc: Replay controls" : "Start / Esc: Replay controls", 44, hud.stripAlpha);
		return false;
	}
private:
	Menu menu_;
	ui::ExportCaptionView caption_;
	rt::ReplayPad pad_;
	ui::ReplayHudFeed feed_;
	std::uint32_t session_ = 0;
	unsigned held_ = 0;
	int slot_ = -1;
	bool focused_ = false;
};
} // namespace

bool DrawReplayLayer(const sf4e::NetplayFacade::RuntimeSnapshot& snapshot, bool shellShown)
{
	static ReplayLayer layer;
	return layer.Draw(snapshot, shellShown);
}
} // namespace sfxte
