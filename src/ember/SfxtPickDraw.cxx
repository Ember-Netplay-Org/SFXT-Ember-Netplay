// SFxT's picker drawn (SfxtPickDraw.hxx).
#include "ember/SfxtPickDraw.hxx"

#include "ember/SfxtCostumes.hxx"
#include "ember/SfxtGemDraw.hxx"
#include "ember/SfxtGemText.hxx"
#include "ember/SfxtLookCache.hxx"
#include "ember/SfxtSaveColours.hxx"
#include "ember/SfxtOverlay.hxx"
#include "ember/SfxtPictures.hxx"
#include "ember/SfxtRoster.hxx"

#include "common/Localization.hxx"
#include "ui/AppearanceGrid.hxx"
#include "ui/RoomCards.hxx"
#include "ui/RowId.hxx"
#include "ui/SelectionLabels.hxx"
#include "ui/Theme.hxx"
#include "ui/V2.hxx"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <cfloat>
#include <cmath>
#include <optional>
#include <string>

namespace sfxte::pickdraw {

namespace {

namespace loc = sf4e::loc;
namespace v2 = sf4e::ui::v2;
namespace words = pickpages::words;
using pickpages::kSlots;
using pickpages::Slot;

// The pane stands this far from the board and the cards.
constexpr float kPaneGap = 24;
// The board's tiles stand this far apart, and the face this far inside its tile.
constexpr float kTileGap = 6;
constexpr float kFaceInset = 2;
// A slot of the team page's pane.
constexpr float kSummarySlotHeight = 96;
constexpr float kSlotGap = 12;
constexpr float kHeadingRoom = 30;
// A tile while the pick cannot change, under ink at this alpha.
constexpr float kLockedShade = .45f;
// A stage card: its picture's height for its width (the game's pictures are cut to 16:9), its caption, and the
// narrowest and widest it goes.
constexpr sf4e::ui::CardShape kStageCardShape{9.f / 16, 96, 300};
constexpr float kCaption = 26;
// A costume's picture: 4:5, as the framing rule makes it (preview::FitRule).
constexpr float kLookAspect = 5.f / 4;

float S()
{
	return sf4e::ui::Scale();
}

ImU32 White(float alpha)
{
	return IM_COL32(255, 255, 255, static_cast<int>(alpha * 255 + .5f));
}

// `image` over all of `box`; false when it has no texture (still loading, or missing).
bool DrawImage(ImDrawList* draw, const sf4e::ui::SelectionImage& image, v2::Box box)
{
	if (!image.texture) return false;
	draw->AddImage(image.texture, box.min, box.max, image.uvMin, image.uvMax, White(1.f));
	return true;
}

// A line of `text` centred across `box`, at its middle.
void CentredName(ImDrawList* draw, v2::Box box, const std::string& text, float size, ImU32 colour)
{
	std::string elided;
	sf4e::ui::DrawCardText(elided, ImVec2(box.min.x + 2 * S(), std::floor((box.min.y + box.max.y - size) * .5f)), box.W() - 4 * S(),
		text, size, colour, true);
}

// Random's mark: a "?" in the heading font, `share` of the box's height, in its middle.
void RandomMark(ImDrawList* draw, v2::Box box, float share, ImU32 colour)
{
	const float size = std::floor(box.H() * share);
	ImFont* font = sf4e::ui::HeadingFont();
	const ImVec2 text = font->CalcTextSizeA(size, FLT_MAX, 0, "?");
	draw->AddText(font, size, ImVec2(std::floor((box.min.x + box.max.x - text.x) * .5f), std::floor((box.min.y + box.max.y - text.y) * .5f)),
		colour, "?");
}

// What a picture the game lacks leaves in its place: the name, where nothing beside the picture says it (a board tile),
// or the ground alone, where the words beside it do (a slot, a stage card's caption).
enum class Missing { Name, Ground };

// A fighter's face in `box`: the game's picture, the ground alone while it loads.
void DrawFace(ImDrawList* draw, v2::Box box, int fighter, Missing missing)
{
	const sf4e::ui::SelectionImage face = overlay::Pictures().Face(fighter);
	if (!DrawImage(draw, face, box) && face.missing && missing == Missing::Name)
		CentredName(draw, box, roster::FighterAt(fighter)->name, (std::min)(ImGui::GetFontSize(), 13 * S()), v2::Colors().muted);
}

// A stage's picture in `box` (its name is always beside it), or the game's Random mark (`stage` < 0); the ink ground
// while it loads or where the game has none.
void DrawStagePicture(ImDrawList* draw, v2::Box box, int stage)
{
	const auto& colours = v2::Colors();
	draw->AddRectFilled(box.min, box.max, colours.ink);
	if (stage >= 0) {
		DrawImage(draw, overlay::Pictures().Stage(stage), box);
		return;
	}
	const sf4e::ui::SelectionImage mark = overlay::Pictures().RandomStage();
	const float side = std::floor(box.H() * .8f);
	const ImVec2 middle((box.min.x + box.max.x) * .5f, (box.min.y + box.max.y) * .5f);
	const v2::Box square{ImVec2(std::floor(middle.x - side * .5f), std::floor(middle.y - side * .5f)),
		ImVec2(std::floor(middle.x + side * .5f), std::floor(middle.y + side * .5f))};
	if (!DrawImage(draw, mark, square) && mark.missing) RandomMark(draw, box, .6f, colours.text);
}

// The words of one line, `size` tall, at `y`, moving it on; nothing when the line would pass `foot`.
void Line(ImDrawList* draw, float x, float& y, float room, float foot, const std::string& text, float size, ImU32 colour,
	ImFont* font = nullptr)
{
	if (y + size > foot) return;
	v2::Text(draw, ImVec2(x, y), room, text, size, colour, font);
	y += size + std::floor(size * .35f);
}

// --- The team ------------------------------------------------------------------------------------------------------

// A slot's face in `box`: the board's face of its fighter, or the game's Random mark for a Random point.
void DrawPortrait(ImDrawList* draw, v2::Box box, const PlayerPick& pick, const pickpages::SlotRows& rows)
{
	const auto& colours = v2::Colors();
	draw->AddRectFilled(box.min, box.max, colours.ink);
	if (pickpages::BoardIdOf(pick, rows.slot) == art::kRandomCell) RandomMark(draw, box, .6f, colours.accent);
	else DrawFace(draw, box, (pick.team.*rows.member).id, Missing::Ground);
}

// A slot's card in the team page's summary: the face on the left, its words beside it (the slot, the fighter, the
// costume and colour).
void DrawSlot(ImDrawList* draw, v2::Box b, const PlayerPick& pick, const pickpages::SlotRows& rows)
{
	const auto& colours = v2::Colors();
	const float s = S(), pad = std::floor((std::min)(10 * s, b.H() * .1f)), side = b.H() - 2 * pad;
	v2::CardGround(draw, b, false, false);
	const v2::Box portrait{ImVec2(b.min.x + pad, b.min.y + pad), ImVec2(b.min.x + pad + side, b.max.y - pad)};
	DrawPortrait(draw, portrait, pick, rows);
	const picks::SfxtFighter& member = pick.team.*rows.member;
	const float x = portrait.max.x + 14 * s, room = b.max.x - x - pad, foot = b.max.y - pad;
	const float title = std::floor((std::min)(20 * s, side * .22f)), note = std::floor((std::min)(14 * s, side * .16f));
	float y = b.min.y + pad;
	Line(draw, x, y, room, foot, v2::Capitals(rows.name), (std::min)(13 * s, note), colours.muted);
	Line(draw, x, y, room, foot, pickpages::NameOf(pick, rows.slot), title, colours.text, sf4e::ui::HeadingFont());
	Line(draw, x, y, room, foot, pickpages::CostumeName(member.costume), note, colours.muted);
	Line(draw, x, y, room, foot, pickpages::ColourName(member.colour), note, colours.muted);
}

// A slot's head in the board's pane: the face, and beside it the slot's name over the fighter's ("Random · Ryu" for
// a Random point), the marked slot's name in the accent. Its sizes follow the head's height, which a short pane cuts.
void DrawSlotHead(ImDrawList* draw, v2::Box b, const PlayerPick& shown, const pickpages::SlotRows& rows, bool marked)
{
	const auto& colours = v2::Colors();
	const float s = S(), pad = std::floor((std::min)(16 * s, b.H() * .12f)), side = b.H() - 2 * pad;
	const float label = std::floor((std::min)(16 * s, side * .3f)), name = std::floor((std::min)(30 * s, side * .46f));
	const v2::Box portrait{ImVec2(b.min.x + pad, b.min.y + pad), ImVec2(b.min.x + pad + side, b.max.y - pad)};
	DrawPortrait(draw, portrait, shown, rows);
	if (marked) v2::Edge(draw, portrait.min, portrait.max, colours.accent, v2::Corner(), 2 * s);
	const float x = portrait.max.x + 16 * s, room = b.max.x - x - pad;
	float y = std::floor((b.min.y + b.max.y - label * 1.35f - name) * .5f);
	Line(draw, x, y, room, b.max.y, v2::Capitals(rows.name), label, marked ? colours.accent : colours.muted);
	Line(draw, x, y, room, b.max.y, pickpages::NameOf(shown, rows.slot), name, colours.text, sf4e::ui::HeadingFont());
}

v2::Box BoxOf(const sf4e::ui::MenuRect& rect)
{
	return {ImVec2(rect.x0, rect.y0), ImVec2(rect.x1, rect.y1)};
}

// The pane's entry `id`: PaneEntries lists every entry LayOutPane places (SfxtPickerTests).
const MenuEntry& PaneEntry(const std::vector<MenuEntry>& entries, const char* id)
{
	const auto entry = std::find_if(entries.begin(), entries.end(), [id](const MenuEntry& e) { return e.id == id; });
	assert(entry != entries.end());
	return *entry;
}

// A value row of the pane, pressed and placed in `b`: where its words lie, `lead` in from the left for a picture. The
// pane gives a row its height, so it cannot grow as a board's 48-pixel row does (LayOutBoardRow): it is the library's
// row layout with the share of a row that cannot grow, the value beside the label in what the label leaves.
struct PaneRowAt {
	sf4e::ui::MenuRowLayout words;
	bool focused, hovered;
};
PaneRowAt PressPaneRow(const std::vector<MenuEntry>& entries, const MenuEntry& e, v2::Box b, MenuNavigation& nav, MenuAction& action,
	float lead = 0)
{
	const float inset = 16 * S(), gap = 8 * S(), left = b.min.x + inset + lead, right = b.max.x - inset;
	const float room = right - left;
	float value = sf4e::ui::FitMenuRow(e, room, gap, false).value;
	// Align the normal stepper arrows across both fighters. A longer value
	// still gets the space measured by the shared menu layout.
	if (e.adjustable) value = (std::max)(value, (std::min)(196 * S(), room * .55f));
	const sf4e::ui::MenuRowLayout words = sf4e::ui::LayOutMenuRow({b.min.x, b.min.y, b.max.x, b.max.y}, left, right,
		value, false, 0, gap);
	return {words, e.id == nav.Focus(), sf4e::ui::PressEntry(nav, entries, e, b, action, false, words).hovered};
}

// The row's words, with `marks` after the label where they fit before the value.
void DrawPaneRowWords(ImDrawList* draw, const MenuEntry& e, const sf4e::ui::MenuRowLayout& at,
	const std::vector<sf4e::ui::SelectionImage>& marks = {})
{
	sf4e::ui::DrawMenuRow(draw, e, at, e.enabled);
	const float s = S(), side = std::floor((std::min)(28 * s, (at.row.y1 - at.row.y0) * .6f)), top = std::floor((at.row.y0 + at.row.y1 - side) * .5f);
	float x = at.label.x0 + ImGui::CalcTextSize(e.label.c_str()).x + 8 * s;
	for (const sf4e::ui::SelectionImage& mark : marks) {
		if (x + side > at.value.x0 - 8 * s) break;
		DrawImage(draw, mark, {ImVec2(x, top), ImVec2(x + side, top + side)});
		x += side + 3 * s;
	}
}

// The pane beside the board (pickpages::LayOutPane): TEAM, a block per slot the player fills (its head, then its
// Costume, Colours and Gems rows, the Gems row with the set's gems as their category icons), the Stage row with the
// stage's picture, and Team and stage at its foot.
void DrawBoardPane(const std::vector<MenuEntry>& entries, MenuNavigation& nav, MenuAction& action, v2::Box pane, const BoardView& view)
{
	const auto& colours = v2::Colors();
	const float s = S();
	ImDrawList* draw = ImGui::GetWindowDrawList();
	v2::SectionHeading(draw, pane.min, v2::Capitals(words::kTeam));
	v2::CutTop(pane, kHeadingRoom * s);
	const pickpages::PaneLayout layout = pickpages::LayOutPane({pane.min.x, pane.min.y, pane.max.x, pane.max.y}, view.filled, s);
	const gems::TeamUnits units = savegems::UnitsOf(savegems::RoomTeam(view.shown.team));
	// Keep full hit targets while insetting hover and focus within the card.
	const auto highlight = [&](v2::Box b, bool focused, bool hovered) {
		const auto inside = v2::Inset(b, 6 * s, (std::min)(3 * s, b.H() * .08f));
		v2::RowGround(draw, inside, focused, hovered);
		if (focused) v2::Focus(draw, inside.min, inside.max);
	};
	const auto row = [&](const char* id, const sf4e::ui::MenuRect& rect, const std::vector<sf4e::ui::SelectionImage>& marks = {}) {
		const MenuEntry& e = PaneEntry(entries, id);
		const v2::Box b = BoxOf(rect);
		const PaneRowAt at = PressPaneRow(entries, e, b, nav, action);
		highlight(b, at.focused, at.hovered);
		DrawPaneRowWords(draw, e, at.words, marks);
	};
	for (const pickpages::SlotBlock& block : layout.slots) {
		const MenuEntry& head = PaneEntry(entries, block.slot.card);
		const v2::Box b = BoxOf(block.head), ground = BoxOf(block.block);
		const bool hovered = sf4e::ui::PressEntry(nav, entries, head, b, action).hovered;
		v2::CardGround(draw, ground, false, false);
		highlight(b, head.id == nav.Focus(), hovered);
		DrawSlotHead(draw, b, view.shown, block.slot, block.slot.slot == view.marked);
		draw->AddLine({b.min.x + 16 * s, b.max.y}, {b.max.x - 16 * s, b.max.y}, colours.border, (std::max)(1.f, s));
		row(block.slot.costume, block.costume);
		row(block.slot.colour, block.colour);
		row(block.slot.gems, block.gems, gemdraw::UnitMarks(units[pickpages::SlotIndex(block.slot.slot)]));
	}
	const MenuEntry& stage = PaneEntry(entries, pickpages::kStage);
	const v2::Box card = BoxOf(layout.stage);
	const float pad = std::floor((std::min)(16 * s, card.H() * .14f));
	const float width = std::floor((std::min)(card.W() * .29f, (card.H() - 2 * pad) / kStageCardShape.aspect));
	const float top = std::floor(card.min.y + (card.H() - width * kStageCardShape.aspect) * .5f);
	const v2::Box picture{ImVec2(card.min.x + pad, top), ImVec2(card.min.x + pad + width, top + width * kStageCardShape.aspect)};
	const PaneRowAt at = PressPaneRow(entries, stage, card, nav, action, picture.W() + pad);
	v2::CardGround(draw, card, at.focused, at.hovered);
	DrawStagePicture(draw, picture, pickpages::StageOf(view.shown.stage));
	DrawPaneRowWords(draw, stage, at.words);
	if (at.focused) v2::Focus(draw, card.min, card.max);
	const MenuEntry& button = PaneEntry(entries, pickpages::kTeamButton);
	const v2::Box foot = BoxOf(layout.button);
	v2::Button(draw, foot, button.label, v2::ButtonKind::Secondary, button.id == nav.Focus(),
		sf4e::ui::PressEntry(nav, entries, button, foot, action).hovered);
}

// --- The board -----------------------------------------------------------------------------------------------------

// A board tile: its face (or Random's mark) on the card ground; the marked slot's fighter with the accent foot; a team
// member's badge across its foot; dimmed while the pick cannot change.
void DrawTile(ImDrawList* draw, const MenuEntry& e, v2::Box b, bool focused, bool hovered, const BoardView& view)
{
	const auto& colours = v2::Colors();
	const float s = S();
	v2::CardGround(draw, b, focused, hovered, e.id == pickpages::CardOf(view.pick, view.marked));
	const v2::Box inside = v2::Inset(b, kFaceInset * s, kFaceInset * s);
	if (e.id == pickpages::kRandomCard) RandomMark(draw, inside, .7f, view.pick.random ? colours.accent : e.enabled ? colours.text : colours.muted);
	else DrawFace(draw, inside, static_cast<int>(e.key), Missing::Name);
	if (!view.editable) draw->AddRectFilled(b.min, b.max, v2::color::Alpha(colours.ink, kLockedShade));
	if (const char* badge = pickpages::BadgeOf(e.id, view.pick, view.filled)) {
		const float tall = ImGui::GetFontSize() + 2 * s;
		sf4e::ui::DrawCardBadge(ImVec2(b.min.x + kFaceInset * s, b.max.y - tall - 4 * s), b.W() - 2 * kFaceInset * s, badge, "team-badge");
	}
	if (focused) v2::Focus(draw, b.min, b.max, false);
}

} // namespace

BodyArea LayOutBody(float height, float paneWidth)
{
	BodyArea area;
	area.origin = ImGui::GetCursorScreenPos();
	area.width = ImGui::GetContentRegionAvail().x;
	area.main = {area.origin, ImVec2(area.origin.x + area.width, area.origin.y + height)};
	area.pane = v2::CutRight(area.main, std::floor((std::min)(paneWidth, area.width * .4f)), kPaneGap * S());
	return area;
}

void EndBody(const BodyArea& area)
{
	ImGui::SetCursorScreenPos(area.origin);
	ImGui::Dummy(ImVec2(area.width, 0));
}

void DrawBoard(const std::vector<MenuEntry>& entries, MenuNavigation& nav, MenuAction& action, float height, const BoardView& view)
{
	// Give the team the space beside the square tiles before taking any width from the roster.
	const float width = ImGui::GetContentRegionAvail().x;
	const float roster = height * view.board.columns / (std::max)(1, view.board.rows);
	const float pane = (std::max)(kPaneWidth * S(), (std::min)(width * .34f, width - roster - kPaneGap * S()));
	const BodyArea area = LayOutBody(height, pane);
	// An empty cell of the game's layout draws nothing.
	const pickpages::BoardGeometry geometry =
		pickpages::FitBoard(view.board, area.main.min.x, area.main.min.y, area.main.W(), area.main.H(), kTileGap * S());
	ImDrawList* draw = ImGui::GetWindowDrawList();
	// The entries' cards are the board's cells, in its order (BoardEntries).
	for (std::size_t i = 0; i < view.board.cells.size() && i < entries.size(); ++i) {
		const MenuEntry& e = entries[i];
		const sf4e::ui::MenuRect tile = geometry.Tile(view.board.cells[i]);
		const v2::Box b{ImVec2(tile.x0, tile.y0), ImVec2(tile.x1, tile.y1)};
		const bool hovered = sf4e::ui::PressEntry(nav, entries, e, b, action).hovered;
		DrawTile(draw, e, b, e.id == nav.Focus(), hovered, view);
	}
	DrawBoardPane(entries, nav, action, area.pane, view);
	EndBody(area);
}

namespace {

// A look's full-body picture in `box`, standing on its foot and centred across: a cut-out figure on the pane itself,
// as SFV Ember's pick page shows its fighter; a walled picture on the card ground. A custom colour shows its own
// picture once the player has left the editor on it, the costume's until then.
void DrawLookPicture(ImDrawList* draw, v2::Box box, const picks::SfxtFighter& member)
{
	const std::optional<costumes::LookPicture> picture = costumes::PictureFor(member.id, member.costume, looks::CustomSlotOf(member.colour));
	if (!picture || !picture->cutOut) v2::CardGround(draw, box, false, false, false);
	const sf4e::ui::SelectionImage image = overlay::Pictures().Look(member.id, member.costume, picture ? picture->customSlot : std::nullopt,
		picture ? std::optional(picture->file) : std::nullopt, costumes::PicturesRevision());
	if (!image.texture || image.width <= 0 || image.height <= 0) return;
	const float inset = 3 * S();
	const float factor = (std::min)((box.W() - 2 * inset) / static_cast<float>(image.width), (box.H() - 2 * inset) / static_cast<float>(image.height));
	const float w = std::floor(static_cast<float>(image.width) * factor), h = std::floor(static_cast<float>(image.height) * factor);
	const ImVec2 min(std::floor((box.min.x + box.max.x - w) * .5f), box.max.y - inset - h);
	DrawImage(draw, image, {min, ImVec2(min.x + w, min.y + h)});
}

// The ten chips of a custom colour as the player's save holds it, one per colour cluster: the palette's colour, or an
// empty chip for a cluster in the costume's own colour (a dot in it for the costume's second colours).
void DrawChips(ImDrawList* draw, ImVec2 at, float room, const std::array<costumes::Chip, looks::kClusters>& chips)
{
	const auto& colours = v2::Colors();
	const float s = S(), gap = 4 * s;
	const float side = std::floor((std::min)(20 * s, (room - gap * (looks::kClusters - 1)) / looks::kClusters));
	for (std::size_t i = 0; i < chips.size(); ++i) {
		const ImVec2 min(at.x + static_cast<float>(i) * (side + gap), at.y), max(min.x + side, min.y + side);
		const costumes::Chip& chip = chips[i];
		if (chip.kind == costumes::Chip::Kind::Palette) draw->AddRectFilled(min, max, IM_COL32(chip.r, chip.g, chip.b, 255));
		else draw->AddRectFilled(min, max, colours.ink);
		if (chip.kind == costumes::Chip::Kind::OwnSecond)
			draw->AddCircleFilled(ImVec2((min.x + max.x) * .5f, (min.y + max.y) * .5f), side * .18f, colours.muted);
		draw->AddRect(min, max, colours.border, 0, 0, std::max(1.f, s));
	}
}

// The look of the slot whose row has the focus, as SF4's and SFV Ember's look pages show it beside their rows: the
// costume's full-body picture, the fighter, the costume and colours, and a custom colour's chips.
void DrawLookPane(ImDrawList* draw, v2::Box room, const PlayerPick& pick, Slot slot)
{
	const float s = S();
	const auto& colours = v2::Colors();
	const pickpages::SlotRows& rows = pickpages::RowsOf(slot);
	const picks::SfxtFighter& member = pick.team.*rows.member;
	v2::SectionHeading(draw, room.min, v2::Capitals(rows.name));
	v2::CutTop(room, kHeadingRoom * s);
	const std::optional<int> custom = looks::CustomSlotOf(member.colour);
	const float words = (20 + 14) * s * 1.35f + (custom ? 28 * s : 0) + 12 * s;
	const float height = std::floor((std::min)(room.W() * kLookAspect, room.H() - words));
	const v2::Box picture = v2::CutTop(room, height, 12 * s);
	const float width = std::floor(height / kLookAspect);
	DrawLookPicture(draw, {ImVec2(std::floor(picture.min.x + (picture.W() - width) * .5f), picture.min.y),
		ImVec2(std::floor(picture.min.x + (picture.W() + width) * .5f), picture.max.y)}, member);
	float y = room.min.y;
	Line(draw, room.min.x, y, room.W(), room.max.y, pickpages::NameOf(pick, slot), 20 * s, colours.text, sf4e::ui::HeadingFont());
	Line(draw, room.min.x, y, room.W(), room.max.y, pickpages::LookName(member),
		14 * s, colours.muted);
	if (!custom) return;
	if (const auto chips = costumes::SlotChips(member.id, member.costume, *custom)) DrawChips(draw, ImVec2(room.min.x, y + 4 * s), room.W(), *chips);
}

// The set of the slot whose Gems row has the focus: its name and the table's rule, then the unit (gemdraw).
void DrawGemPane(ImDrawList* draw, v2::Box room, const PlayerPick& pick, Slot slot, const pickpages::GemRow& row)
{
	const float s = S();
	const auto& colours = v2::Colors();
	const pickpages::SlotRows& rows = pickpages::RowsOf(slot);
	const picks::SfxtFighter& member = pick.team.*rows.member;
	v2::SectionHeading(draw, room.min, v2::Capitals(std::string(rows.name) + " " + words::kGems));
	v2::CutTop(room, kHeadingRoom * s);
	const savegems::Option& set = pickpages::ShownSet(row, member.gems);
	v2::CutTop(room, v2::Heading(draw, room.min, room.W(), set.name, 20 * s, colours.text), 4 * s);
	v2::CutTop(room, v2::Heading(draw, room.min, room.W(), row.rule, 13 * s, colours.muted, ImGui::GetFont()), 14 * s);
	if (const std::optional<gems::Unit> unit = savegems::UnitFor(set.choice, member.id))
		gemdraw::DrawUnit(draw, room, *unit, gemtext::GameWords());
}

} // namespace

void DrawTeamPane(const PlayerPick& pick, const std::string& focus, const pickpages::GemRows& gemRows,
	std::span<const pickpages::SlotRows> filled)
{
	const float s = S();
	ImDrawList* draw = ImGui::GetWindowDrawList();
	const ImVec2 at = ImGui::GetCursorScreenPos(), size = ImGui::GetContentRegionAvail();
	v2::Box room{at, ImVec2(at.x + size.x, at.y + size.y)};
	if (const std::optional<Slot> slot = pickpages::SlotOfRow(focus)) {
		if (pickpages::IsGemsRow(focus)) DrawGemPane(draw, room, pick, *slot, gemRows[pickpages::SlotIndex(*slot)]);
		else DrawLookPane(draw, room, pick, *slot);
		return;
	}
	v2::SectionHeading(draw, room.min, v2::Capitals(words::kTeam));
	v2::CutTop(room, kHeadingRoom * s);
	for (const pickpages::SlotRows& rows : filled)
		DrawSlot(draw, v2::CutTop(room, kSummarySlotHeight * s, kSlotGap * s), pick, rows);
	v2::CutTop(room, 8 * s);
	v2::SectionHeading(draw, room.min, v2::Capitals(loc::T("selection.stage")));
	v2::CutTop(room, kHeadingRoom * s);
	const int stage = pickpages::StageOf(pick.stage);
	const v2::Box picture = v2::CutTop(room, std::floor(room.W() * kStageCardShape.aspect), 8 * s);
	DrawStagePicture(draw, picture, stage);
	v2::Text(draw, room.min, room.W(), sf4e::ui::StageLabel(static_cast<int>(pick.stage), nullptr), 16 * s, v2::Colors().text);
}

void DrawStageCards(const std::vector<MenuEntry>& entries, MenuNavigation& nav, MenuAction& action, float height,
	const PlayerPick& pick)
{
	const auto& colours = v2::Colors();
	const float s = S(), gap = 8 * s, caption = kCaption * s, font = (std::min)(ImGui::GetFontSize(), 15 * s);
	const BodyArea area = LayOutBody(height, kPaneWidth * s);
	const sf4e::ui::GalleryGrid grid = sf4e::ui::FitGallery(entries.size(), area.main.W(), area.main.H(), gap, kStageCardShape.aspect,
		caption, kStageCardShape.narrowest * s, kStageCardShape.widest * s);
	ImDrawList* draw = ImGui::GetWindowDrawList();
	const std::string saved = pickpages::StageCardOf(pick.stage);
	for (std::size_t i = 0; i < entries.size(); ++i) {
		const MenuEntry& e = entries[i];
		const sf4e::ui::GalleryGrid::Offset place = grid.Cell(i, area.main.W(), gap);
		const v2::Box b{ImVec2(area.main.min.x + place.x, area.main.min.y + place.y),
			ImVec2(area.main.min.x + place.x + grid.width, area.main.min.y + place.y + grid.height)};
		const bool hovered = sf4e::ui::PressEntry(nav, entries, e, b, action).hovered, focused = e.id == nav.Focus();
		v2::CardGround(draw, b, focused, hovered, e.id == saved);
		const int stage = e.id == pickpages::kRandomStageCard ? -1 : static_cast<int>(e.key);
		DrawStagePicture(draw, {ImVec2(b.min.x + 3 * s, b.min.y + 3 * s), ImVec2(b.max.x - 3 * s, b.max.y - caption)}, stage);
		std::string elided;
		sf4e::ui::DrawCardText(elided, ImVec2(b.min.x + 4 * s, b.max.y - caption + (caption - font) * .5f), grid.width - 8 * s, e.label,
			font, e.id == saved ? colours.accent : e.enabled ? colours.text : colours.muted, true);
		if (e.id == saved) sf4e::ui::DrawCardBadge(ImVec2(b.min.x + 6 * s, b.min.y + 6 * s), grid.width * .5f, loc::T("selection.saved"), "saved-badge");
		if (focused) v2::Focus(draw, b.min, b.max, false);
	}
	// The pane: the focused stage larger, its name and its floors.
	const auto focused = std::find_if(entries.begin(), entries.end(), [&](const MenuEntry& e) { return e.id == nav.Focus(); });
	if (focused != entries.end() && area.pane.W() > 0) {
		v2::Box room = area.pane;
		v2::SectionHeading(draw, room.min, v2::Capitals(loc::T("selection.stage")));
		v2::CutTop(room, kHeadingRoom * s);
		const int stage = focused->id == pickpages::kRandomStageCard ? -1 : static_cast<int>(focused->key);
		DrawStagePicture(draw, v2::CutTop(room, std::floor(room.W() * kStageCardShape.aspect), 10 * s), stage);
		v2::Text(draw, room.min, room.W(), focused->label, 20 * s, colours.text, sf4e::ui::HeadingFont());
		v2::CutTop(room, 30 * s);
		const int floors = stage < 0 ? 0 : roster::StageAt(stage)->floors;
		v2::Text(draw, room.min, room.W(),
			stage < 0 ? std::string(words::kRandomStage) : floors > 1 ? std::to_string(floors) + " " + words::kFloors : std::string(),
			14 * s, colours.muted);
	}
	EndBody(area);
}

} // namespace sfxte::pickdraw
