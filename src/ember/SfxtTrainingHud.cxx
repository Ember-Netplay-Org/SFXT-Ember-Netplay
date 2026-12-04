// Ember over SFxT's Training battle (SfxtTrainingHud.hxx). The room line and the call's band are SFV Ember's
// (SfvHud.cxx DrawRoomLine, DrawChallengerBand), placed for SFxT's HUD; the frame meter is SfxtFrameMeter's.
#include "ember/SfxtTrainingHud.hxx"

#include "ember/SfxtFrameMeter.hxx"
#include "ember/SfxtTraining.hxx"

#include "common/Localization.hxx"
#include "common/PadKind.hxx"
#include "common/ProductIdentity.hxx"
#include "session/RoomQueries.hxx"
#include "ui/GameMenu.hxx"
#include "ui/Lineup.hxx"
#include "ui/MenuGlyphs.hxx"
#include "ui/Theme.hxx"
#include "ui/TrainingInRoom.hxx"
#include "ui/V2.hxx"

#include <imgui.h>

#include <algorithm>
#include <cfloat>
#include <string>

namespace sfxte {

namespace {

// The room line's top, as a share of the screen's height: under SFxT's life bars, timer and the partners' portraits.
constexpr float kRoomLineTop = .23f;
// The band's top: across the middle of the screen, above the fighters' heads.
constexpr float kBannerTop = .40f;

// Where a member waiting in Training stands in their room: one muted line on a band of the theme's ink, the names
// shortened to fit within two fifths of the screen (SF4's TrainingRoomLine).
void DrawRoomLine(const sf4e::ui::TrainingRoomStatus& status)
{
	if (status.Empty()) return;
	const ImGuiViewport* vp = ImGui::GetMainViewport();
	ImDrawList* draw = ImGui::GetForegroundDrawList();
	ImFont* font = ImGui::GetFont();
	const float s = sf4e::ui::Scale(), size = ImGui::GetFontSize() * .9f;
	const auto width = [&](const std::string& text) { return font->CalcTextSizeA(size, FLT_MAX, 0, text.c_str()).x; };
	// The players' names give way, Ember's words keep their room: the two names share what is left of two fifths of
	// the screen.
	const bool hasRoom = !status.room.empty(), hasOpponent = !status.opponent.empty();
	const std::string mark = "W";
	const float fixed = width(sf4e::ui::TrainingRoomLine(status, hasRoom ? mark : std::string(), mark)) - (hasRoom ? width(mark) : 0) -
		(hasOpponent ? width(mark) : 0);
	const float spare = (std::max)(0.f, vp->Size.x * .4f - fixed), least = width("W...");
	const float roomWidth = hasRoom ? width(status.room) : 0, opponentWidth = hasOpponent ? width(status.opponent) : 0;
	const float half = hasRoom && hasOpponent ? spare / 2 : spare;
	const float roomFits = (std::min)(roomWidth, (std::max)(half, spare - (std::min)(opponentWidth, half)));
	const float opponentFits = (std::min)(opponentWidth, spare - roomFits);
	const auto fit = [&](const std::string& text, float room) {
		if (width(text) <= room) return text;
		std::string cut = text;
		while (!cut.empty() && width(cut + "...") > room) {
			do cut.pop_back(); while (!cut.empty() && (static_cast<unsigned char>(cut.back()) & 0xC0) == 0x80);
			if (!cut.empty() && static_cast<unsigned char>(cut.back()) >= 0xC0) cut.pop_back();
		}
		return cut + "...";
	};
	const std::string line = sf4e::ui::TrainingRoomLine(status, hasRoom ? fit(status.room, (std::max)(least, roomFits)) : std::string(),
		hasOpponent ? fit(status.opponent, (std::max)(least, opponentFits)) : std::string());
	sf4e::ui::NoteUserText(line);
	const float lineWidth = width(line), padX = 10 * s, padY = 4 * s;
	const ImVec2 at(vp->Pos.x + (vp->Size.x - lineWidth) / 2, vp->Pos.y + vp->Size.y * kRoomLineTop);
	const auto& colors = sf4e::ui::v2::Colors();
	draw->AddRectFilled(ImVec2(at.x - padX, at.y - padY), ImVec2(at.x + lineWidth + padX, at.y + size + padY), sf4e::ui::v2::color::Alpha(colors.ink, .72f));
	draw->AddText(font, size, at, colors.muted, line.c_str());
}

// The call back from Training: the words across the middle of the screen on a band of ink closed by the theme's
// hairlines, in the accent and still rather than flashing; under them, smaller, who sat down and their team as the room
// names it (`team`: the lineup's name, "Ryu & Ken"; empty while they have shared no pick), and go now's prompt.
void DrawChallengerBand(const sf4e::ui::ChallengerCall& call, const std::string& team)
{
	const ImGuiViewport* vp = ImGui::GetMainViewport();
	ImDrawList* draw = ImGui::GetForegroundDrawList();
	ImFont* font = ImGui::GetFont();
	const auto& colors = sf4e::ui::v2::Colors();
	const ImU32 rule = sf4e::ui::palette::Rgb(ember::ProductTheme().rule);
	const std::string text = sf4e::ui::v2::Capitals(sf4e::loc::T("training.challenger"));
	// A long translation in a narrow window shrinks to nine tenths of its width.
	const float tall = vp->Size.y * .065f, wide = font->CalcTextSizeA(tall, FLT_MAX, 0, text.c_str()).x;
	const float size = wide > vp->Size.x * .9f ? tall * vp->Size.x * .9f / wide : tall;
	const ImVec2 extent = font->CalcTextSizeA(size, FLT_MAX, 0, text.c_str());
	const float small = size * .42f, glyph = small * 1.4f, gap = small * 1.5f;
	const std::string goLabel =
		call.goNowGlyph ? sf4e::ui::PromptLabel(call.goNowGlyph, sf4e::loc::T("training.go_now"), sf4e::ui::MenuPromptBrand()) : std::string();
	const float goWidth = call.goNowGlyph ? glyph + small * .35f + font->CalcTextSizeA(small, FLT_MAX, 0, goLabel.c_str()).x : 0;
	std::string who = call.opponent;
	if (!who.empty() && !team.empty()) who += "  \xC2\xB7  " + team;
	// Only the name gives way, so go now is never pushed off the screen.
	const float whoRoom = vp->Size.x * .9f - goWidth - (call.goNowGlyph ? gap : 0);
	if (!who.empty() && font->CalcTextSizeA(small, FLT_MAX, 0, who.c_str()).x > whoRoom) {
		const char* end = nullptr;
		font->CalcTextSizeA(small, (std::max)(1.f, whoRoom - font->CalcTextSizeA(small, FLT_MAX, 0, "...").x), 0, who.c_str(), nullptr, &end);
		who = std::string(who.c_str(), end) + "...";
	}
	const float whoWidth = who.empty() ? 0 : font->CalcTextSizeA(small, FLT_MAX, 0, who.c_str()).x;
	const bool second = !who.empty() || call.goNowGlyph;
	const float y = vp->Pos.y + vp->Size.y * kBannerTop, pad = size * .45f, below = second ? glyph + size * .3f : 0;
	const float top = y - pad, bottom = y + extent.y + pad + below, hairline = (std::max)(1.f, sf4e::ui::Scale());
	draw->AddRectFilled(ImVec2(vp->Pos.x, top), ImVec2(vp->Pos.x + vp->Size.x, bottom), sf4e::ui::v2::color::Alpha(colors.ink, .86f));
	draw->AddRectFilled(ImVec2(vp->Pos.x, top), ImVec2(vp->Pos.x + vp->Size.x, top + hairline), rule);
	draw->AddRectFilled(ImVec2(vp->Pos.x, bottom - hairline), ImVec2(vp->Pos.x + vp->Size.x, bottom), rule);
	draw->AddText(font, size, ImVec2(vp->Pos.x + (vp->Size.x - extent.x) / 2, y), colors.accent, text.c_str());
	if (!second) return;
	const float lineY = y + extent.y + size * .25f;
	float x = vp->Pos.x + (vp->Size.x - whoWidth - goWidth - (whoWidth && goWidth ? gap : 0)) / 2;
	if (!who.empty()) {
		sf4e::ui::NoteUserText(call.opponent);
		draw->AddText(font, small, ImVec2(x, lineY + (glyph - small) / 2), colors.text, who.c_str());
		x += whoWidth + gap;
	}
	if (call.goNowGlyph) {
		sf4e::ui::DrawPromptGlyph(draw, call.goNowGlyph, ImVec2(x, lineY), glyph, sf4e::ui::MenuArt(), glyph / 32);
		draw->AddText(font, small, ImVec2(x + glyph + small * .35f, lineY + (glyph - small) / 2), colors.text, goLabel.c_str());
	}
}

} // namespace

void DrawTrainingHud(const sf4e::NetplayFacade::RuntimeSnapshot& snapshot, bool shellShown, unsigned unread, bool focused)
{
	const TrainingView training = ReadTrainingView();
	const bool over = training.available && !shellShown && !training.paused;
	// As SF4 and SFV Ember decide it: this battle is called only while the room's call stands for it and its countdown runs.
	const auto& call = snapshot.trainingCall;
	const bool called = training.leavingIn > 0 && call.Live() && call.generation == training.generation && training.leavingCall == call.serial;
	DrawFrameMeter(over && !called);
	if (!over) return;
	const bool inRoom = snapshot.session.room == sf4e::netplay::RoomState::Joined;
	if (!called) {
		if (inRoom) DrawRoomLine(sf4e::ui::DescribeTrainingRoom(snapshot.Room(), unread));
		return;
	}
	sf4e::ui::ChallengerCall challenger;
	std::string team;
	if (inRoom) {
		challenger = sf4e::ui::DescribeChallenger(snapshot.Room(), call);
		// The opponent's team as the room's seats name it (the library's lineup: both fighters of an SFxT pick).
		if (const sf4e::room::Member* opponent = sf4e::room::FindMember(snapshot.Room(), call.opponent))
			if (const sf4e::ui::SeatLook look = sf4e::ui::SharedLook(*opponent); look.picked) team = sf4e::ui::LineupName(look.lineup);
	}
	challenger.called = true;
	// Behind another window only the pad's View can go now (SfxtShell takes it), so the band offers that one there;
	// Enter needs the focus.
	const bool padBehind = !focused && snapshot.inputDevice.connected && snapshot.inputDevice.type == sf4e::input::PadXInput;
	if (focused || padBehind) challenger.goNowGlyph = sf4e::ui::GoNowGlyph(focused ? sf4e::ui::MenuPromptDevice() : sf4e::input::PadXInput);
	DrawChallengerBand(challenger, team);
}

} // namespace sfxte
