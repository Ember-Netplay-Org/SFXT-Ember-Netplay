// SFxT's gems drawn in the picker's panes (SfxtGemDraw.hxx).
#include "ember/SfxtGemDraw.hxx"

#include "ember/SfxtOverlay.hxx"
#include "ember/SfxtPickDraw.hxx"
#include "ember/SfxtPictures.hxx"
#include "ember/SfxtPortraits.hxx"
#include "ember/SfxtPickStore.hxx"
#include "ember/SfxtRoster.hxx"

#include "ui/GameMenu.hxx"
#include "ui/RoomCards.hxx"
#include "ui/Theme.hxx"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

namespace sfxte::gemdraw {

namespace {

using art::GemArt;

// The game's pictures (unscaled): an icon 32 square, drawn at that size beside a gem's name and on a card, 22 beside a
// line; a pip 17x13, drawn half again as large.
constexpr float kIcon = 32;
constexpr float kLineIcon = 22;
constexpr float kPipWidth = 26;
constexpr float kPipHeight = 20;
constexpr float kPipGap = 6;
constexpr float kHeadingRoom = 30;
constexpr const char* kSlotsUsed = "Slots used ";
constexpr const char* kWithIt = "This set with it";
constexpr const char* kNoGemHere = "Empty: this place carries no gem.";
// The Gems page's cards (unscaled): a card, the gap between two, a row's heading, the copy button; a refused card under
// ink at this alpha.
constexpr float kCardWidth = 150;
constexpr float kCardHeight = 100;
constexpr float kCardGap = 8;
constexpr float kRowArrow = 20; // the strip each side of a row that has more cards than fit, for its < and >
constexpr float kButtonHeight = 48;
constexpr float kButtonWidth = 320;
constexpr float kRefusedShade = .5f;
constexpr const char* kInUse = "In use";
constexpr const char* kOf = " of ";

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
	v2::Text(draw, ImVec2(x + 6 * s, room.min.y + 3 * s), room.max.x - x - 6 * s, kSlotsUsed + std::to_string(gems::CostOf(unit)), 14 * s,
		colours.muted);
	v2::CutTop(room, height + 4 * s, 8 * s);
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

// A Gems page card: its gems' category icons along the top (an empty place's outline where it has none), its name at the
// foot; the set in use marked between them; a set the table refuses dimmed.
void DrawCard(ImDrawList* draw, const gemchoice::Card& card, v2::Box b, bool focused, bool hovered)
{
	const auto& colours = v2::Colors();
	const float s = S(), pad = 8 * s, icon = kIcon * s, font = (std::min)(ImGui::GetFontSize(), 15 * s);
	v2::CardGround(draw, b, focused, hovered, card.equipped);
	if (card.kind == gemchoice::CardKind::Set && card.choice != gems::Choice::None) {
		for (int place = 0; place < gempages::kPlaces; ++place) {
			const ImVec2 at(b.min.x + pad + static_cast<float>(place) * (icon + 4 * s), b.min.y + pad);
			if (const gems::GemRecord* gem = gems::Find(card.unit[static_cast<std::size_t>(place)])) Picture(draw, IconOf(*gem), at, ImVec2(icon, icon));
			else draw->AddRect(at, ImVec2(at.x + icon, at.y + icon), colours.border, 0, 0, std::max(1.f, s));
		}
	}
	std::string elided;
	sf4e::ui::DrawCardText(elided, ImVec2(b.min.x + pad, b.max.y - pad - font), b.W() - 2 * pad, card.name, font,
		card.equipped ? colours.accent : colours.text);
	if (card.equipped) sf4e::ui::DrawCardBadge(ImVec2(b.max.x - pad, b.min.y + pad + icon + 4 * s), b.W() - 2 * pad, kInUse, "gem-in-use", true);
	if (card.refusal) draw->AddRectFilled(b.min, b.max, v2::color::Alpha(colours.ink, kRefusedShade));
	if (focused) v2::Focus(draw, b.min, b.max, false);
}

// One fighter's row of cards in `room` (`cardHeight` tall under its heading): as many as fit, from the page of them that
// holds the focus, else the set in use; a row with more than fit says which of them show, with a < or > where more are.
void DrawCardRow(ImDrawList* draw, v2::Box room, float cardHeight, pickpages::Slot slot, const std::vector<sf4e::ui::MenuEntry>& entries,
	sf4e::ui::MenuNavigation& nav, sf4e::ui::MenuAction& action, const std::vector<gemchoice::Card>& cards)
{
	const float s = S(), width = kCardWidth * s, gap = kCardGap * s;
	std::vector<std::size_t> row;
	std::optional<std::size_t> focusedAt, equippedAt;
	for (std::size_t n = 0; n < cards.size(); ++n) {
		if (cards[n].slot != slot) continue;
		if (cards[n].id == nav.Focus()) focusedAt = row.size();
		if (cards[n].equipped) equippedAt = row.size();
		row.push_back(n);
	}
	if (row.empty()) return;
	const std::size_t anchor = focusedAt.value_or(equippedAt.value_or(0));
	const auto fitting = [&](float across) { return std::max<std::size_t>(1, static_cast<std::size_t>((across + gap) / (width + gap))); };
	const bool paged = fitting(room.W()) < row.size();
	const float arrow = paged ? kRowArrow * s : 0;
	const std::size_t fit = fitting(room.W() - 2 * arrow);
	const std::size_t first = anchor / fit * fit, last = (std::min)(row.size(), first + fit);
	const gemchoice::Card& any = cards[row.front()];
	v2::SectionHeading(draw, room.min, v2::Capitals(std::string(pickpages::RowsOf(slot).name) + gemtext::kSeparator +
		roster::FighterAt(any.fighter)->name));
	if (paged)
		v2::TextEnd(draw, room.min, room.W(), std::to_string(first + 1) + "-" + std::to_string(last) + kOf + std::to_string(row.size()), 13 * s,
			v2::Colors().muted);
	v2::CutTop(room, kHeadingRoom * s);
	const float arrowY = room.min.y + (cardHeight - 18 * s) * .5f;
	if (first > 0) v2::Text(draw, ImVec2(room.min.x, arrowY), arrow, "<", 18 * s, v2::Colors().accent, nullptr, true);
	if (last < row.size()) v2::Text(draw, ImVec2(room.max.x - arrow, arrowY), arrow, ">", 18 * s, v2::Colors().accent, nullptr, true);
	for (std::size_t at = first; at < last; ++at) {
		const std::size_t n = row[at];
		const float x = room.min.x + arrow + static_cast<float>(at - first) * (width + gap);
		const v2::Box b{ImVec2(x, room.min.y), ImVec2(x + width, room.min.y + cardHeight)};
		const bool hovered = sf4e::ui::PressEntry(nav, entries, entries[n], b, action).hovered;
		DrawCard(draw, cards[n], b, entries[n].id == nav.Focus(), hovered);
	}
}

// The Gems page's pane: the focused card's set, its name, why the table refuses it or what it does, and its gems.
void DrawChoicePane(ImDrawList* draw, v2::Box room, const sf4e::ui::MenuEntry& focused, const gemchoice::Card* card)
{
	const float s = S();
	const auto& colours = v2::Colors();
	v2::SectionHeading(draw, room.min, v2::Capitals(card ? pickpages::RowsOf(card->slot).name : focused.label));
	v2::CutTop(room, kHeadingRoom * s);
	if (card) v2::CutTop(room, v2::Heading(draw, room.min, room.W(), card->name, 20 * s, colours.text), 4 * s);
	if (!card || card->refusal || card->unit == gems::kEmptyUnit)
		v2::CutTop(room, v2::Heading(draw, room.min, room.W(), focused.detail, 13 * s, colours.muted, ImGui::GetFont()), 14 * s);
	if (card && card->unit != gems::kEmptyUnit) DrawUnit(draw, room, card->unit, gemtext::GameWords());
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

std::vector<sf4e::ui::SelectionImage> TabPictures()
{
	std::vector<sf4e::ui::SelectionImage> pictures(1); // All: none
	for (const GemArt icon : kIcons) pictures.push_back(overlay::Pictures().Gem(icon));
	return pictures;
}

void DrawChoiceCards(const std::vector<sf4e::ui::MenuEntry>& entries, sf4e::ui::MenuNavigation& nav, sf4e::ui::MenuAction& action,
	float height, const std::vector<gemchoice::Card>& cards)
{
	const float s = S();
	ImDrawList* draw = ImGui::GetWindowDrawList();
	const pickdraw::BodyArea area = pickdraw::LayOutBody(height);
	v2::Box room = area.main;
	const v2::Box button = v2::CutBottom(room, kButtonHeight * s, 16 * s);
	const float rowHeight = std::floor(room.H() * .5f), cardHeight = (std::min)(kCardHeight * s, rowHeight - (kHeadingRoom + 16) * s);
	for (const pickpages::SlotRows& slot : pickpages::kSlots)
		DrawCardRow(draw, v2::CutTop(room, kHeadingRoom * s + cardHeight, 16 * s), cardHeight, slot.slot, entries, nav, action, cards);
	const sf4e::ui::MenuEntry& copy = entries.back();
	const v2::Box copyBox{button.min, ImVec2((std::min)(button.max.x, button.min.x + kButtonWidth * s), button.max.y)};
	const bool hovered = sf4e::ui::PressEntry(nav, entries, copy, copyBox, action).hovered;
	v2::Button(draw, copyBox, copy.label, v2::ButtonKind::Secondary, copy.id == nav.Focus(), hovered, copy.enabled);
	const auto focused = std::find_if(entries.begin(), entries.end(), [&](const sf4e::ui::MenuEntry& e) { return e.id == nav.Focus(); });
	if (focused != entries.end() && area.pane.W() > 0) DrawChoicePane(draw, area.pane, *focused, gemchoice::CardWithId(cards, focused->id));
	pickdraw::EndBody(area);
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
