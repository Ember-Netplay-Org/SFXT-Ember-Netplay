// SFxT's gems drawn in the picker's panes (SfxtGemDraw.hxx).
#include "ember/SfxtGemDraw.hxx"

#include "ember/SfxtOverlay.hxx"
#include "ember/SfxtPictures.hxx"
#include "ember/SfxtPortraits.hxx"
#include "ember/SfxtPickStore.hxx"

#include "ui/Theme.hxx"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

namespace sfxte::gemdraw {

namespace {

using art::GemArt;

// The game's pictures at their own sizes (unscaled): an icon 32 square, drawn 24 beside a gem's name and 18 beside a line;
// a pip 17x13.
constexpr float kIcon = 24;
constexpr float kLineIcon = 18;
constexpr float kPipWidth = 17;
constexpr float kPipHeight = 13;
constexpr float kPipGap = 5;
constexpr float kHeadingRoom = 30;
constexpr const char* kSlotsUsed = "Slots used ";
constexpr const char* kWithIt = "This set with it";
constexpr const char* kNoGemHere = "Empty: this place carries no gem.";

float S()
{
	return sf4e::ui::Scale();
}

// A category's icon and slot pip (gemtext::CategoryOf: the boost categories, then Assist).
constexpr std::array<GemArt, gemtext::kCategories> kIcons = {
	GemArt::Attack, GemArt::Defense, GemArt::Speed, GemArt::Vitality, GemArt::CrossGauge, GemArt::Assist};
constexpr std::array<GemArt, gemtext::kCategories> kPips = {
	GemArt::PipAttack, GemArt::PipDefense, GemArt::PipSpeed, GemArt::PipVitality, GemArt::PipCrossGauge, GemArt::PipAssist};

GemArt IconOf(const gems::GemRecord& gem)
{
	return kIcons[static_cast<std::size_t>(gemtext::CategoryOf(gem))];
}

GemArt PipOf(const gems::GemRecord& gem)
{
	return kPips[static_cast<std::size_t>(gemtext::CategoryOf(gem))];
}

void Picture(ImDrawList* draw, GemArt art, ImVec2 at, ImVec2 size)
{
	const sf4e::ui::SelectionImage image = overlay::Pictures().Gem(art);
	if (image.texture) draw->AddImage(image.texture, at, ImVec2(at.x + size.x, at.y + size.y), image.uvMin, image.uvMax);
}

// A line of words `size` tall, with the picture `art` before it when it has one, cut off the top of `room`.
void Line(ImDrawList* draw, v2::Box& room, const std::string& text, float size, ImU32 colour, std::optional<GemArt> art = std::nullopt)
{
	const float s = S();
	if (text.empty() || room.H() < size) return;
	float indent = 0;
	if (art) {
		const float side = kLineIcon * s;
		Picture(draw, *art, ImVec2(room.min.x, room.min.y + std::floor((size * 1.2f - side) * .5f)), ImVec2(side, side));
		indent = side + 6 * s;
	}
	const float height = v2::Heading(draw, ImVec2(room.min.x + indent, room.min.y), room.W() - indent, text, size, colour, ImGui::GetFont());
	v2::CutTop(room, height, 3 * s);
}

void DrawPips(ImDrawList* draw, v2::Box& room, const gems::Unit& unit)
{
	const float s = S(), width = kPipWidth * s, height = kPipHeight * s;
	float x = room.min.x;
	for (int place = 0; place < gempages::kPlaces; ++place) {
		const gems::GemRecord* gem = gems::Find(unit[static_cast<std::size_t>(place)]);
		Picture(draw, gem ? PipOf(*gem) : GemArt::PipEmpty, ImVec2(x, room.min.y + 2 * s), ImVec2(width, height));
		x += width + kPipGap * s;
	}
	const auto& colours = v2::Colors();
	v2::Text(draw, ImVec2(x + 6 * s, room.min.y), room.max.x - x - 6 * s, kSlotsUsed + std::to_string(gems::CostOf(unit)), 13 * s, colours.muted);
	v2::CutTop(room, 18 * s, 8 * s);
}

// One gem as the game's Gem Customize screen tells it: its icon and name, its type and cost, what sets it off, what it
// does (up or down) and for how long, and an assist gem's cost.
void DrawGem(ImDrawList* draw, v2::Box& room, const gems::GemRecord& gem, const gemtext::Words& words)
{
	const float s = S();
	const auto& colours = v2::Colors();
	const gemtext::GemSheet sheet = gemtext::SheetOf(gem, words);
	const float icon = kIcon * s;
	if (room.H() < icon) return;
	Picture(draw, IconOf(gem), room.min, ImVec2(icon, icon));
	const ImVec2 beside(room.min.x + icon + 8 * s, room.min.y);
	const float nameHeight = v2::Heading(draw, beside, room.W() - icon - 8 * s, sheet.name, 15 * s, colours.text, sf4e::ui::HeadingFont());
	v2::Text(draw, ImVec2(beside.x, beside.y + nameHeight), room.W() - icon - 8 * s, sheet.kind + gemtext::kSeparator + sheet.slots, 12 * s,
		colours.muted);
	v2::CutTop(room, (std::max)(icon, nameHeight + 16 * s), 6 * s);
	Line(draw, room, sheet.condition, 14 * s, colours.text);
	for (const gemtext::GemLine& effect : sheet.effects) Line(draw, room, effect.text, 14 * s, colours.text, effect.lowers ? GemArt::Down : GemArt::Up);
	Line(draw, room, sheet.duration, 13 * s, colours.muted, GemArt::Duration);
	Line(draw, room, sheet.penalty, 13 * s, colours.muted, GemArt::Down);
	v2::CutTop(room, 10 * s);
}

v2::Box PaneRoom()
{
	const ImVec2 at = ImGui::GetCursorScreenPos(), size = ImGui::GetContentRegionAvail();
	return {at, ImVec2(at.x + size.x, at.y + size.y)};
}

} // namespace

void DrawUnit(ImDrawList* draw, v2::Box& room, const gems::Unit& unit, const gemtext::Words& words)
{
	DrawPips(draw, room, unit);
	for (const std::uint16_t id : unit)
		if (const gems::GemRecord* gem = gems::Find(id)) DrawGem(draw, room, *gem, words);
}

std::vector<sf4e::ui::SelectionImage> UnitMarks(const gems::Unit& unit)
{
	std::vector<sf4e::ui::SelectionImage> marks;
	for (const std::uint16_t id : unit)
		if (const gems::GemRecord* gem = gems::Find(id)) marks.push_back(overlay::Pictures().Gem(IconOf(*gem)));
	return marks;
}

void DrawSetPane(const gempages::Editing& editing, const GemSet& set)
{
	const float s = S();
	const auto& colours = v2::Colors();
	ImDrawList* draw = ImGui::GetWindowDrawList();
	v2::Box room = PaneRoom();
	v2::SectionHeading(draw, room.min, v2::Capitals(OwnSetLabel(editing.set)));
	v2::CutTop(room, kHeadingRoom * s);
	if (!set.name.empty()) v2::CutTop(room, v2::Heading(draw, room.min, room.W(), set.name, 20 * s, colours.text), 6 * s);
	DrawUnit(draw, room, set.unit, gemtext::GameWords());
}

void DrawListPane(const gempages::Editing& editing, const GemSet& set, const std::string& focus)
{
	const float s = S();
	const auto& colours = v2::Colors();
	ImDrawList* draw = ImGui::GetWindowDrawList();
	v2::Box room = PaneRoom();
	v2::SectionHeading(draw, room.min, v2::Capitals("Gem " + std::to_string(editing.place + 1)));
	v2::CutTop(room, kHeadingRoom * s);
	const std::optional<std::uint16_t> id = gempages::GemOfCard(focus);
	const gems::GemRecord* gem = id ? gems::Find(*id) : nullptr;
	if (gem) DrawGem(draw, room, *gem, gemtext::GameWords());
	else Line(draw, room, kNoGemHere, 14 * s, colours.muted);
	v2::CutTop(room, 6 * s);
	Line(draw, room, kWithIt, 12 * s, colours.muted);
	const bool fits = !id || !gempages::Refusal(set, editing.place, *id);
	DrawPips(draw, room, fits ? gempages::WithGem(set, editing.place, id.value_or(gems::kNoGem)).unit : set.unit);
}

} // namespace sfxte::gemdraw
