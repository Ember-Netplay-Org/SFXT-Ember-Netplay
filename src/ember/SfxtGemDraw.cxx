// SFxT's gems drawn in the picker: the pieces, a gem's sheet, a unit, and the gem pages' panes (SfxtGemDraw.hxx,
// SfxtGemPieces.hxx).
#include "ember/SfxtGemDraw.hxx"
#include "ember/SfxtGemPieces.hxx"

#include "ember/SfxtOverlay.hxx"
#include "ember/SfxtPictures.hxx"
#include "ember/SfxtPickStore.hxx"

#include "ui/GameMenu.hxx"
#include "ui/Theme.hxx"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <optional>

namespace sfxte::gemdraw {

namespace {

using art::GemArt;
using pieces::S;

// How large a gem's sheet is drawn (logical pixels): its icon, its name, its type and cost, its lines, its quieter lines
// (how long, an assist's cost), the picture beside a line, and a unit's pips (the HUD's 17x13 art) with its slot count.
struct SheetSize {
	float icon, name, kind, text, quiet, lineIcon, pipWidth, pipHeight, pipText;
};
// The team page's pane, 380 wide; three gems in a gem page's pane; the one gem the list's pane explains.
constexpr SheetSize kTeamSheet{32, 15, 12, 14, 13, 22, 26, 20, 14};
constexpr SheetSize kSetSheet{44, 20, 14, 17, 16, 24, 36, 28, 17};
constexpr SheetSize kGemSheet{64, 28, 16, 20, 18, 28, 36, 28, 17};

constexpr float kPipGap = 6;
constexpr float kPanePad = 22;
constexpr float kPaneTitle = 26;
constexpr float kPaneLine = 18;
// The share of a gem page's body its pane takes, and the gap before it.
constexpr float kPaneShare = .4f;
constexpr float kPaneGap = 24;
// How much darker a gem page's body is than the menu's backdrop, and a refused card or row under its ink.
constexpr float kBodyShade = .5f;
constexpr float kDimmed = .55f;

constexpr const char* kSlotsUsed = "Slots used ";
constexpr const char* kWithIt = "This set with it";
constexpr const char* kKeptAsMade = "Changes are saved as you make them.";
constexpr const char* kNoGemsYet = "No gems yet: choose one for Gem 1.";
constexpr const char* kCannotGo = "Can't go in Gem ";
constexpr const char* kEmptyAbout = "Takes the gem out of Gem ";
constexpr const char* kEmptyAboutEnd = ". The gems after it move up.";
constexpr const char* kSavesAsYouGo = "Saves as you edit";
constexpr const char* kSaved = "Saved";
constexpr const char* kNotSaved = "Not saved";

// A category's icon and slot pip (gemtext::CategoryOf: the boost categories, then Assist).
constexpr std::array<GemArt, gemtext::kCategories> kIcons = {
	GemArt::Attack, GemArt::Defense, GemArt::Speed, GemArt::Vitality, GemArt::CrossGauge, GemArt::Assist};
constexpr std::array<GemArt, gemtext::kCategories> kPips = {
	GemArt::PipAttack, GemArt::PipDefense, GemArt::PipSpeed, GemArt::PipVitality, GemArt::PipCrossGauge, GemArt::PipAssist};

GemArt PipOf(const gems::GemRecord& gem)
{
	return kPips[static_cast<std::size_t>(gemtext::CategoryOf(gem))];
}

void Image(ImDrawList* draw, GemArt art, ImVec2 at, ImVec2 size)
{
	const sf4e::ui::SelectionImage image = overlay::Pictures().Gem(art);
	if (image.texture) draw->AddImage(image.texture, at, ImVec2(at.x + size.x, at.y + size.y), image.uvMin, image.uvMax);
}

// A line of words `size` tall, with the picture `art` before it when it has one, cut off the top of `room`.
void Line(ImDrawList* draw, v2::Box& room, const std::string& text, float size, ImU32 colour, float lineIcon,
	std::optional<GemArt> art = std::nullopt)
{
	const float s = S();
	if (text.empty() || room.H() < size) return;
	float indent = 0;
	if (art) {
		const float side = lineIcon * s;
		pieces::Picture(draw, *art, ImVec2(room.min.x, room.min.y + std::floor((size * v2::HeadingLine - side) * .5f)), side);
		indent = side + 8 * s;
	}
	const float height = v2::Heading(draw, ImVec2(room.min.x + indent, room.min.y), room.W() - indent, text, size, colour, ImGui::GetFont());
	v2::CutTop(room, height, size * .3f);
}

void DrawPips(ImDrawList* draw, v2::Box& room, const gems::Unit& unit, const SheetSize& size)
{
	const float s = S(), width = size.pipWidth * s, height = size.pipHeight * s;
	float x = room.min.x;
	for (int place = 0; place < gempages::kPlaces; ++place) {
		const gems::GemRecord* gem = gems::Find(unit[static_cast<std::size_t>(place)]);
		Image(draw, gem ? PipOf(*gem) : GemArt::PipEmpty, ImVec2(x, room.min.y), ImVec2(width, height));
		x += width + kPipGap * s;
	}
	v2::Text(draw, ImVec2(x + 8 * s, room.min.y + (height - size.pipText * s) * .5f), room.max.x - x - 8 * s,
		kSlotsUsed + std::to_string(gems::CostOf(unit)), size.pipText * s, v2::Colors().muted);
	v2::CutTop(room, height, 12 * s);
}

// One gem as the game's Gem Customize screen tells it: its icon and name, its type and cost, what sets it off, what it
// does (up or down) and for how long, and an assist gem's cost.
void DrawGem(ImDrawList* draw, v2::Box& room, const gems::GemRecord& gem, const gemtext::Words& words, const SheetSize& size)
{
	const float s = S();
	const auto& colours = v2::Colors();
	const gemtext::GemSheet sheet = gemtext::SheetOf(gem, words);
	const float icon = size.icon * s, beside = icon + 12 * s;
	if (room.H() < icon) return;
	pieces::Picture(draw, pieces::IconOf(gem), room.min, icon);
	const ImVec2 at(room.min.x + beside, room.min.y);
	const float nameHeight = v2::Heading(draw, at, room.W() - beside, sheet.name, size.name * s, colours.text, sf4e::ui::HeadingFont());
	const float kindHeight = v2::Heading(draw, ImVec2(at.x, at.y + nameHeight), room.W() - beside, sheet.kind + gemtext::kSeparator + sheet.slots,
		size.kind * s, colours.muted, ImGui::GetFont());
	v2::CutTop(room, (std::max)(icon, nameHeight + kindHeight), size.text * .5f * s);
	Line(draw, room, sheet.condition, size.text * s, colours.text, size.lineIcon);
	for (const gemtext::GemLine& effect : sheet.effects)
		Line(draw, room, effect.text, size.text * s, colours.text, size.lineIcon, effect.lowers ? GemArt::Down : GemArt::Up);
	Line(draw, room, sheet.duration, size.quiet * s, colours.muted, size.lineIcon, GemArt::Duration);
	Line(draw, room, sheet.penalty, size.quiet * s, colours.muted, size.lineIcon, GemArt::Down);
	v2::CutTop(room, size.text * .8f * s);
}

void DrawUnitAt(ImDrawList* draw, v2::Box& room, const gems::Unit& unit, const gemtext::Words& words, const SheetSize& size)
{
	DrawPips(draw, room, unit, size);
	for (const std::uint16_t id : unit)
		if (const gems::GemRecord* gem = gems::Find(id)) DrawGem(draw, room, *gem, words, size);
}

// A pane's title, cut off the top of `room`.
void Title(ImDrawList* draw, v2::Box& room, const std::string& text)
{
	const float s = S();
	v2::CutTop(room, v2::Heading(draw, room.min, room.W(), text, kPaneTitle * s, v2::Colors().text, sf4e::ui::HeadingFont()), 10 * s);
}

// A pane's sentence, cut off the top of `room`.
void Sentence(ImDrawList* draw, v2::Box& room, const std::string& text, ImU32 colour)
{
	const float s = S();
	v2::CutTop(room, v2::Heading(draw, room.min, room.W(), text, kPaneLine * s, colour, ImGui::GetFont()), 16 * s);
}

// A pane's room inside its edge.
v2::Box PaneRoom(v2::Box pane)
{
	const float pad = kPanePad * S();
	return v2::Inset(pane, pad, pad);
}

} // namespace

namespace pieces {

float S()
{
	return sf4e::ui::Scale();
}

GemBody LayOutGemBody(float height)
{
	const float s = S();
	const auto& colours = v2::Colors();
	GemBody body;
	body.origin = ImGui::GetCursorScreenPos();
	body.width = ImGui::GetContentRegionAvail().x;
	body.main = {body.origin, ImVec2(body.origin.x + body.width, body.origin.y + height)};
	ImDrawList* draw = ImGui::GetWindowDrawList();
	v2::Ground(draw, body.main.min, body.main.max, v2::color::Alpha(colours.ink, kBodyShade), v2::Corner());
	body.pane = v2::CutRight(body.main, std::floor(body.width * kPaneShare), kPaneGap * s);
	v2::Ground(draw, body.pane.min, body.pane.max, v2::PanelGround(), v2::Corner());
	body.main = v2::Inset(body.main, 12 * s, 12 * s);
	return body;
}

void EndGemBody(const GemBody& body)
{
	ImGui::SetCursorScreenPos(body.origin);
	ImGui::Dummy(ImVec2(body.width, 0));
}

art::GemArt IconOf(const gems::GemRecord& gem)
{
	return kIcons[static_cast<std::size_t>(gemtext::CategoryOf(gem))];
}

void Picture(ImDrawList* draw, art::GemArt art, ImVec2 at, float side)
{
	Image(draw, art, at, ImVec2(side, side));
}

void EmptySlot(ImDrawList* draw, ImVec2 at, float side)
{
	if (overlay::Pictures().Gem(GemArt::Slot).texture) return Picture(draw, GemArt::Slot, at, side);
	draw->AddRect(at, ImVec2(at.x + side, at.y + side), v2::Colors().border, v2::Corner(), 0, sf4e::ui::Hairline());
}

float BadgeWidth(const std::string& text, float size)
{
	const float s = S();
	return 8 * s + size * .8f + 6 * s + ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0, text.c_str()).x + 10 * s;
}

float BadgeHeight(float size)
{
	return size + 10 * S();
}

float CheckBadge(ImDrawList* draw, ImVec2 at, const std::string& text, float size)
{
	const float s = S(), width = BadgeWidth(text, size), height = BadgeHeight(size), tick = size * .8f;
	const auto& colours = v2::Colors();
	v2::Ground(draw, at, ImVec2(at.x + width, at.y + height), v2::color::Alpha(colours.text, .14f), v2::Corner());
	const float x = at.x + 8 * s, y = at.y + height * .5f;
	const ImVec2 points[] = {ImVec2(x, y), ImVec2(x + tick * .36f, y + tick * .32f), ImVec2(x + tick, y - tick * .38f)};
	draw->AddPolyline(points, 3, colours.text, ImDrawFlags_None, 2 * s);
	draw->AddText(ImGui::GetFont(), size, ImVec2(x + tick + 6 * s, at.y + 5 * s), colours.text, text.c_str());
	return width;
}

void BoxText(ImDrawList* draw, v2::Box box, const std::string& text, float size, ImU32 colour, ImFont* font)
{
	if (text.empty() || box.W() <= 0) return;
	const ImVec2 need = font->CalcTextSizeA(size, FLT_MAX, box.W(), text.c_str());
	const bool fits = need.y <= box.H();
	const float y = fits ? box.min.y + std::floor((box.H() - need.y) * .5f) : box.min.y;
	// Where it does not fit, the lines that fit whole: never half a line.
	const float line = font->CalcTextSizeA(size, FLT_MAX, 0, "Ag").y;
	const ImVec4 clip(box.min.x, box.min.y, box.max.x, fits ? box.max.y : box.min.y + std::floor(box.H() / line) * line);
	draw->AddText(font, size, ImVec2(box.min.x, y), colour, text.c_str(), nullptr, box.W(), &clip);
}

void Dimmed(ImDrawList* draw, v2::Box box)
{
	v2::Ground(draw, box.min, box.max, v2::color::Alpha(v2::Colors().ink, kDimmed), v2::Corner());
}

void DrawChoicePane(ImDrawList* draw, v2::Box pane, const MenuEntry& focused, const gemchoice::Card* card)
{
	const float s = S();
	const auto& colours = v2::Colors();
	v2::Box room = PaneRoom(pane);
	Title(draw, room, card ? card->name : focused.label);
	if (card && card->equipped) {
		const float size = 15 * s;
		CheckBadge(draw, room.min, pieces::kInUse, size);
		v2::CutTop(room, BadgeHeight(size), 12 * s);
	}
	const bool fixedWords = !card || card->refusal || card->unit == gems::kEmptyUnit;
	if (fixedWords) Sentence(draw, room, focused.detail, card && card->refusal ? colours.text : colours.muted);
	if (card && card->unit != gems::kEmptyUnit) DrawUnitAt(draw, room, card->unit, gemtext::GameWords(), kSetSheet);
}

void DrawSetPane(ImDrawList* draw, v2::Box pane, const gempages::Editing& editing, const GemSet& set)
{
	const auto& colours = v2::Colors();
	v2::Box room = PaneRoom(pane);
	const std::string label = OwnSetLabel(editing.set);
	Title(draw, room, set.name.empty() ? label : label + gemtext::kSeparator + set.name);
	Sentence(draw, room, kKeptAsMade, colours.muted);
	if (set.unit == gems::kEmptyUnit) Sentence(draw, room, kNoGemsYet, colours.text);
	DrawUnitAt(draw, room, set.unit, gemtext::GameWords(), kSetSheet);
}

void DrawListPane(ImDrawList* draw, v2::Box pane, const ListView& view, const MenuEntry& focused)
{
	const float s = S();
	const auto& colours = v2::Colors();
	v2::Box room = PaneRoom(pane);
	const std::string place = std::to_string(view.editing.place + 1);
	const std::optional<std::uint16_t> id = gempages::GemOfCard(focused.id);
	const std::optional<std::string> refusal = id ? gempages::Refusal(view.set, view.editing.place, *id) : std::nullopt;
	if (const gems::GemRecord* gem = id ? gems::Find(*id) : nullptr) {
		DrawGem(draw, room, *gem, gemtext::GameWords(), kGemSheet);
		if (refusal) Sentence(draw, room, kCannotGo + place + ": " + *refusal, colours.text);
	} else if (focused.id == gempages::kEmptyCard) {
		Title(draw, room, focused.label);
		Sentence(draw, room, kEmptyAbout + place + kEmptyAboutEnd, colours.muted);
	} else {
		Title(draw, room, focused.label);
		Sentence(draw, room, focused.detail, colours.muted);
	}
	v2::CutTop(room, 8 * s);
	Line(draw, room, kWithIt, 16 * s, colours.muted, kGemSheet.lineIcon);
	// The set as Select would leave it: with the gem where the set takes it, without the place's gem on Empty.
	const bool changes = focused.id == gempages::kEmptyCard || (id && !refusal);
	DrawPips(draw, room, changes ? gempages::WithGem(view.set, view.editing.place, id.value_or(gems::kNoGem)).unit : view.set.unit, kGemSheet);
}

} // namespace pieces

void DrawUnit(ImDrawList* draw, v2::Box& room, const gems::Unit& unit, const gemtext::Words& words)
{
	DrawUnitAt(draw, room, unit, words, kTeamSheet);
}

std::vector<sf4e::ui::SelectionImage> UnitMarks(const gems::Unit& unit)
{
	std::vector<sf4e::ui::SelectionImage> marks;
	for (const std::uint16_t id : unit)
		if (const gems::GemRecord* gem = gems::Find(id)) marks.push_back(overlay::Pictures().Gem(pieces::IconOf(*gem)));
	return marks;
}

std::vector<sf4e::ui::SelectionImage> TabPictures()
{
	std::vector<sf4e::ui::SelectionImage> pictures(1); // All: none
	for (const GemArt icon : kIcons) pictures.push_back(overlay::Pictures().Gem(icon));
	return pictures;
}

v2::HeaderChip SaveChip(gempages::SaveState saved)
{
	const auto& colours = v2::Colors();
	switch (saved) {
	case gempages::SaveState::Untouched: return {kSavesAsYouGo, colours.muted};
	case gempages::SaveState::Saved: return {kSaved, colours.ready};
	case gempages::SaveState::Failed: return {kNotSaved, colours.danger};
	}
	return {kSavesAsYouGo, colours.muted};
}

} // namespace sfxte::gemdraw
