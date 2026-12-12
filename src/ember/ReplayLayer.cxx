// SFxT's replay overlay. The shell, pad samples and playback all run on the game thread.
#include "ember/SfxtReplays.hxx"
#include "ember/RoomBattle.hxx"
#include "ember/SfxtOverlay.hxx"
#include "ember/SfxtPads.hxx"
#include "ember/SfxtTrainingBattle.hxx"
#include "sf4e/sf4e__NetplayFacade.hxx"

#include "common/Localization.hxx"
#include "ui/MenuGlyphs.hxx"
#include "ui/V2.hxx"
#include "ui/ReplayPlaybackHud.hxx"
#include "ui/ReplaysView.hxx"
#include "ui/Theme.hxx"

#include <imgui.h>
#include <array>
#include <cstdio>
#include <optional>

namespace sfxte {
namespace {
namespace rt = sf4e::replaytransport;
namespace pad = sf4e::input::xinput;
namespace ui = sf4e::ui;
namespace v2 = ui::v2;
using rt::Command;
using v2::Box;
using sf4e::loc::T;

const char* PadName(const char* id)
{
	const auto glyph = ui::BrandGlyph(id, ui::MenuPromptBrand(), ui::MenuPromptNames());
	return *glyph.name ? glyph.name : id;
}

const char* Speed(int divisor)
{
	return T(divisor == 4 ? "replays.controls.speed_quarter" : divisor == 2 ? "replays.controls.speed_half" : "replays.controls.speed_full");
}

const char* Opponent(sf4e::takeover::Other other)
{
	using sf4e::takeover::Other;
	switch (other) {
	case Other::FollowReplay: return T("replays.takeover.other_follow");
	case Other::Stand: return T("replays.takeover.other_stand");
	case Other::Block: return T("replays.takeover.other_block");
	case Other::LowBlock: return T("replays.takeover.other_low");
	}
	return "";
}

void Timeline(ImDrawList* draw, Box b, const rt::SeekView& seek, float alpha)
{
	using v2::color::Alpha;
	const auto& c = v2::Colors();
	const float y = (b.min.y + b.max.y) / 2, r = b.H() * .25f;
	const auto x = [&](unsigned frame) { return b.min.x + b.W() * (std::min)(frame, seek.total) / seek.total; };
	draw->AddLine({b.min.x, y}, {b.max.x, y}, Alpha(c.muted, alpha * .42f), r);
	draw->AddLine({b.min.x, y}, {x(seek.position), y}, Alpha(c.accent, alpha), r);
	const auto mark = [&](unsigned frame) { draw->AddLine({x(frame), b.min.y}, {x(frame), b.max.y}, Alpha(c.accentLight, alpha), r * .65f); };
	if (seek.loop != rt::LoopPhase::Off) mark(seek.markA);
	if (seek.loop == rt::LoopPhase::Looping) mark(seek.markB);
	draw->AddCircleFilled({x(seek.position), y}, r * 1.35f, Alpha(c.text, alpha));
}

// A single line below the game's gauges. The full shortcut reference belongs in the menu.
void Dock(const rt::View& v, const ui::ReplayHudView& hud)
{
	using v2::color::Alpha;
	const float alpha = v.seek.seeking ? 1.f : hud.stripAlpha;
	if (alpha <= 0) return;
	const auto& c = v2::Colors();
	const auto* vp = ImGui::GetMainViewport();
	const float s = (std::min)(vp->Size.x / 1280, vp->Size.y / 720);
	const float cx = vp->GetCenter().x, bottom = vp->Pos.y + vp->Size.y - 6*s;
	Box bar{{cx - 494*s, bottom - 42*s}, {cx + 494*s, bottom}};
	auto* draw = ImGui::GetForegroundDrawList();
	v2::Ground(draw, bar.min, bar.max, Alpha(c.ink, .94f * alpha), v2::Corner());
	bar = v2::Inset(bar, 16*s, 12*s);
	const auto text = [&](Box b, const char* label, ImU32 color) {
		v2::Text(draw, b.min, b.W(), label, 17*s, Alpha(color, alpha));
	};
	const bool padHints = v.device == rt::Device::Pad;
	if (!v.armed && v.seek.seeking) {
		text(bar, "Reloading replay...", c.text);
		return;
	}
	char info[96];
	std::snprintf(info, sizeof info, "%s / Esc   Controls", PadName(v.FileInputs() ? "View" : "Start"));
	text(v2::CutRight(bar, 190*s), info, c.text);
	if (!v.FileInputs()) {
		text(v2::CutLeft(bar, 220*s), v.takeover == sf4e::takeover::Phase::RoundOver ? "ROUND OVER" :
		     v.plan.side ? "P2   TAKEOVER" : "P1   TAKEOVER", c.accentLight);
		text(v2::CutRight(bar, 125*s), Opponent(v.plan.other), c.accentLight);
		text(bar, padHints ? "Tap View   Retry       Hold View   Back to replay" : "F6   Retry       F7   Back to replay       F8   Opponent", c.text);
		return;
	}
	char elapsed[16], total[16];
	rt::FormatClock(v.cursor, elapsed);
	rt::FormatClock(v.seek.total, total);
	text(v2::CutLeft(bar, 94*s), v.seek.seeking ? "SEEKING" : v.paused ? "PAUSED" : "REPLAY", c.accentLight);
	text(v2::CutLeft(bar, 60*s), Speed(v.divisor), c.text);
	std::snprintf(info, sizeof info, "%s / %s", elapsed, total);
	text(v2::CutLeft(bar, 185*s), info, c.text);
	std::snprintf(info, sizeof info, "Frame %u", v.cursor);
	text(v2::CutRight(bar, 148*s), info, c.text);
	std::snprintf(info, sizeof info, "%s   %s", padHints ? PadName("RB") : "F1", T(v.paused ? "replays.controls.play" : "replays.controls.pause"));
	const char* hint = info;
	if (hud.unavailable) hint = "Fight only";
	else if (v.seek.loop == rt::LoopPhase::MarkedA) hint = "Loop start set";
	else if (v.seek.loop == rt::LoopPhase::Looping) hint = "Loop A - B";
	text(v2::CutRight(bar, 150*s), hint, c.muted);
	Timeline(draw, v2::Inset(bar, 16*s, 1*s), v.seek, alpha);
}

struct Option {
	Command command;
	const char* label;
	const char* shortcut;
	const char* value;
	bool enabled;
};

// Two columns of commands, then a footer. The initial selection is always safe to confirm.
class Menu {
	static constexpr int rows = 6, back = 2 * rows, restart = back + 1, stop = back + 2;
	using Items = std::array<Option, back>;
	int selected_ = back;
	bool padHints_ = false;
public:
	void Open(bool pad) { selected_ = back; padHints_ = pad; }

	void Draw(ReplayPlayback& playback, unsigned down, bool keys)
	{
		auto& controls = playback.Controls();
		const auto& v = controls.View();
		const auto pressed = [keys](ImGuiKey key) { return keys && ImGui::IsKeyPressed(key, false); };
		const bool file = v.FileInputs(), seek = file && v.offer.seek, take = controls.CanTakeover();
		const bool confirm = pressed(ImGuiKey_Enter);
		const int dy = (down & pad::DPadUp) || pressed(ImGuiKey_UpArrow) ? -1 : (down & pad::DPadDown) || pressed(ImGuiKey_DownArrow) ? 1 : 0;
		const int dx = (down & pad::DPadLeft) || pressed(ImGuiKey_LeftArrow) ? -1 : (down & pad::DPadRight) || pressed(ImGuiKey_RightArrow) ? 1 : 0;
		if (down || dx || dy || confirm) padHints_ = down != 0;
		const auto on = [](bool enabled) { return sf4e::loc::T(enabled ? "common.on" : "common.off"); };
		const Items items{{
			{Command::TogglePause, T(controls.Paused() ? "replays.controls.play" : "replays.controls.pause"), "F1", "", file},
			{Command::CycleSpeed, T("replays.controls.speed"), "F3 / F4", Speed(v.divisor), file},
			{Command::StepBack, T("replays.controls.step_back"), "Comma", "1 frame", seek},
			{Command::Step, T("replays.controls.step"), "F2", "1 frame", file},
			{Command::JumpBack, "Jump back", "Left", "5 sec", seek},
			{Command::JumpForward, "Jump forward", "Right", "5 sec", seek},
			{Command::Inputs, T("replays.controls.inputs"), "F9", on(v.lanes), file && v.offer.inputs},
			{Command::Meter, T("replays.controls.meter"), "F5", on(v.meter), v.offer.meter},
			{Command::Loop, T("replays.controls.loop"), "L", v.seek.loop == rt::LoopPhase::Off ? "Set A" : v.seek.loop == rt::LoopPhase::MarkedA ? "Set B" : "Clear", seek},
			{Command::TakeoverOther, "Opponent", "F8", Opponent(v.plan.other), take},
			{Command::TakeoverPrimary, file ? "Take over P1" : T("replays.takeover.retry"), "F6", "", take},
			{Command::TakeoverSecondary, file ? "Take over P2" : T("replays.takeover.back"), "F7", "", take},
		}};
		Navigate(dx, dy, file, seek, items);
		const auto click = Paint(v, items);
		if (!overlay::GameWindowFocused()) return;
		const int action = (down & pad::A) || confirm ? selected_ : click.row;
		if (click.frame) controls.SeekTo(*click.frame);
		else if (action == stop) playback.Stop();
		else if (action == back) controls.ToggleMenu();
		else if (action >= 0) {
			const auto command = action == restart ? Command::Restart : items[action].command;
			controls.Apply(command, padHints_ ? rt::Device::Pad : rt::Device::Keyboard);
			if (rt::KindOf(command) != rt::Kind::Layer && command != Command::CycleSpeed && command != Command::TakeoverOther) controls.ToggleMenu();
		}
	}

private:
	static bool Clicked(int id, Box b)
	{
		ImGui::SetCursorScreenPos(b.min);
		ImGui::PushID(id);
		const bool click = ImGui::InvisibleButton("##control", {b.W(), b.H()});
		ImGui::PopID();
		return click;
	}

	void Navigate(int dx, int dy, bool file, bool seek, const Items& items)
	{
		const auto enabled = [&](int i) { return i < back ? items[i].enabled : i != restart || seek; };
		if (dy) {
			const int column = selected_ < back ? selected_ / rows : (!file || selected_ == stop ? 1 : 0);
			int row = selected_ < back ? selected_ % rows : rows;
			do {
				row = (row + dy + rows + 1) % (rows + 1);
				selected_ = row == rows ? back : column * rows + row;
			} while (!enabled(selected_));
		} else if (dx) {
			if (selected_ >= back) {
				do { selected_ = back + (selected_ - back + dx + 3) % 3; } while (!enabled(selected_));
			} else {
				const int across = (selected_ + rows) % back;
				if (enabled(across)) selected_ = across;
			}
		}
	}

	struct Click {
		int row = -1;
		std::optional<int> frame;
	};

	Click Paint(const rt::View& v, const Items& items) const
	{
		Click click;
		const bool file = v.FileInputs(), seek = file && v.offer.seek;
		const auto* vp = ImGui::GetMainViewport();
		const float s = (std::min)(vp->Size.x / 1280, vp->Size.y / 720);
		const auto& c = v2::Colors();
		ImGui::GetBackgroundDrawList()->AddRectFilled(vp->Pos, {vp->Pos.x + vp->Size.x, vp->Pos.y + vp->Size.y}, v2::color::Alpha(c.ink, .55f));
		ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Always, {.5f, .5f});
		ImGui::SetNextWindowSize({924*s, 560*s});
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
		if (ImGui::Begin("###SFxT replay controls", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground |
		                 ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoScrollWithMouse)) {
			auto* draw = ImGui::GetWindowDrawList();
			const auto pos = ImGui::GetWindowPos();
			Box body{pos, {pos.x + 924*s, pos.y + 560*s}};
			v2::Ground(draw, body.min, body.max, v2::color::Alpha(c.ink, .98f), v2::Corner());
			v2::Edge(draw, body.min, body.max, c.border, v2::Corner(), s);
			body = v2::Inset(body, 26*s, 22*s);
			Box title = v2::CutTop(body, 42*s);
			v2::Text(draw, title.min, title.W(), "Replay controls", 29*s, c.text, ui::HeadingFont());
			char elapsed[16], total[16], info[90];
			rt::FormatClock(v.cursor, elapsed);
			rt::FormatClock(v.seek.total, total);
			std::snprintf(info, sizeof info, "Frame %u     /     %s  of  %s", v.cursor, elapsed, total);
			v2::TextEnd(draw, {title.min.x, title.min.y + 7*s}, title.W(), info, 18*s, c.muted);
			const Box track = v2::CutTop(body, 20*s, 16*s);
			Timeline(draw, track, v.seek, 1.f);
			if (seek && Clicked(-1, track))
				click.frame = static_cast<int>((ImGui::GetMousePos().x - track.min.x) / track.W() * v.seek.total);
			Box hints = v2::CutBottom(body, 18*s, 16*s);
			v2::Text(draw, hints.min, hints.W(), padHints_ ? "D-pad   Navigate       A   Select       B   Back" : "Arrows   Navigate       Enter   Select       Esc   Back", 16*s, c.muted);
			v2::TextEnd(draw, hints.min, hints.W(), file ? "Going back reloads the match" : "Takeover", 16*s, c.muted);
			Box buttons = v2::CutBottom(body, 48*s, 18*s);
			const float buttonWidth = (buttons.W() - 24*s) / 3;
			for (int i = back; i <= stop; ++i) {
				const auto b = v2::CutLeft(buttons, buttonWidth, 12*s);
				if (Clicked(i, b) && (i != restart || seek)) click.row = i;
				const auto kind = i == back ? v2::ButtonKind::Primary : i == stop ? v2::ButtonKind::Danger : v2::ButtonKind::Secondary;
				const char* label = i == back ? "Return to replay" : i == stop ? sf4e::loc::T("room.stop_watching") : padHints_ ? "Restart   /   Down" : "Restart   /   Home";
				v2::Button(draw, b, label, kind, selected_ == i, ImGui::IsItemHovered(), (i != restart || seek));
			}
			PaintOptions(draw, body, v, items, s, click.row);
		}
		ImGui::End();
		ImGui::PopStyleVar();
		return click;
	}

	const char* Shortcut(const Option& item, const rt::View& v) const
	{
		if (!padHints_) return item.shortcut;
		if (!v.FileInputs()) {
			if (item.command == Command::TakeoverPrimary) return "Tap View";
			if (item.command == Command::TakeoverSecondary) return "Hold View";
			return "";
		}
		if (item.command == Command::JumpBack || item.command == Command::JumpForward) return item.shortcut;
		for (const auto& binding : rt::kPadBindings)
			if (binding.command == item.command && binding.Offered(v.offer)) return PadName(binding.legend);
		return "";
	}

	void PaintOptions(ImDrawList* draw, Box body, const rt::View& v, const Items& items, float s, int& action) const
	{
		const auto& c = v2::Colors();
		const float width = (body.W() - 18*s) / 2;
		for (int col = 0; col < 2; ++col) {
			auto column = v2::CutLeft(body, width, 18*s);
			v2::Text(draw, v2::CutTop(column, 30*s).min, width, col ? "ANALYSIS & PRACTICE" : "PLAYBACK", 16*s, c.accentLight, ui::HeadingFont());
			const float height = (column.H() - (rows - 1)*4*s) / rows;
			for (int row = 0; row < rows; ++row) {
				const int i = col * rows + row;
				const auto& item = items[i];
				auto b = v2::CutTop(column, height, 4*s);
				if (Clicked(i, b) && item.enabled) action = i;
				v2::CardGround(draw, b, selected_ == i, item.enabled && ImGui::IsItemHovered());
				if (selected_ == i) v2::Focus(draw, b.min, b.max);
				b = v2::Inset(b, 14*s, (height - 19*s) / 2);
				const auto key = v2::CutLeft(b, 94*s, 10*s);
				if (item.enabled) {
					v2::Text(draw, key.min, key.W(), Shortcut(item, v), 17*s, c.muted, ui::HeadingFont());
					v2::TextEnd(draw, b.min, b.W(), item.value, 18*s, c.accentLight);
				}
				v2::Text(draw, b.min, *item.value ? b.W() - 110*s : b.W(), item.label, 19*s, item.enabled ? c.text : c.muted);
			}
		}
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
		const unsigned word = sample.physical | sample.dpad | sample.triggers;
		const unsigned navigation = word | sample.directions;
		const bool fresh = session_ != view.session || slot_ != slot || !focused_;
		const unsigned down = !fresh && active ? navigation & ~held_ : 0;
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
		held_ = navigation;
		const bool keys = active && !ImGui::GetIO().WantTextInput && !ImGui::GetIO().KeyAlt;
		const bool back = keys && ImGui::IsKeyPressed(ImGuiKey_Escape, false);
		const bool open = controls.Menu();
		const bool toggle = back || (down & pad::Start) || (open && (down & pad::B)) ||
		                    ((down & pad::View) && view.FileInputs());
		const auto mode = !active || toggle || open ? rt::PadMode::Blocked : rt::PadModeOf(false, view.takeover);
		Command commands[rt::kMostPadCommands];
		const int n = pad_.Sample(word, ImGui::GetTime(), mode, view.offer, commands);
		if (toggle) {
			menu_.Open(down != 0);
			controls.ToggleMenu();
		} else if (open) {
			if (!shown && view.armed) menu_.Draw(playback, down, keys);
		} else if (active) {
			for (int i = 0; i < n; ++i) controls.Apply(commands[i], rt::Device::Pad);
			if (keys) ui::SendReplayKeys(view.offer, [&](Command command) { controls.Apply(command, rt::Device::Keyboard); });
		}
		if (shown || (!view.armed && !view.seek.seeking)) return false;
		if (controls.Menu()) return true;
		ui::ReplayHudView hud;
		feed_.Fill(hud, replays, true, false, GetTickCount64() / 1000.0);

		if (view.armed && hud.lanes) ui::DrawReplayLanes(hud);
		if (view.armed && hud.meter) DrawReplayMeter();
		Dock(view, hud);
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
