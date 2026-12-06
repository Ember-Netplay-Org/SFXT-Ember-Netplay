// The gem pages' own sides (SfxtGemDraw.hxx): the Gems page's cards, the editor's set rows and its list, each beside its
// pane (SfxtGemPieces.hxx). Every box a row is drawn in is placed (PressEntry), so the pad moves by where it is.
#include "ember/SfxtGemDraw.hxx"
#include "ember/SfxtGemPieces.hxx"

#include "ui/AppearanceGrid.hxx"
#include "ui/GameMenu.hxx"
#include "ui/Theme.hxx"

#include <imgui.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <optional>
#include <utility>

namespace sfxte::gemdraw {

namespace {

using pieces::S;

// The Gems page's cards (logical pixels): three icons across the top, at most this large (three times the game's 32),
// the name under them in room for two lines; a card's height for its width as FitGallery reckons it (a third of the
// width for the icons, the rest fixed: the pads, the gap and the caption, less what the icons' share leaves to the pads
// and gaps across), its narrowest and widest for that reckoning (DrawChoiceCards then widens the columns to the side's
// width), the gap between two; the copy button under them.
constexpr float kCardPad = 14;
constexpr float kIconGap = 8;
constexpr float kLargestIcon = 96;
constexpr float kCaptionText = 46;
constexpr float kCardIconShare = 1.f / 3;
constexpr float kCardCaption = 2 * kCardPad + kIconGap + kCaptionText - (2 * kCardPad + 2 * kIconGap) / 3;
constexpr float kNarrowestCard = 120;
constexpr float kWidestCard = 3 * (kLargestIcon + 2 * kCardPad + kIconGap + kCaptionText - kCardCaption);
constexpr float kCardGap = 12;
constexpr float kCardName = 18;
constexpr float kBadgeText = 14;
constexpr float kButtonHeight = 48;
constexpr float kButtonWidth = 320;

// The editor's set page: Name's row, a place's row at its tallest and shortest, its label's column, and the buttons.
constexpr float kNameRow = 64;
constexpr float kPlaceTallest = 104;
constexpr float kPlaceShortest = 72;
constexpr float kLabelColumn = 110;
constexpr float kRowGap = 10;
constexpr float kActionWidth = 220;

// The list: the search field, a row, the icon on it, the gap between rows, a category's heading in All.
constexpr float kSearchHeight = 56;
constexpr float kListRow = 64;
constexpr float kRowIcon = 40;
constexpr float kListGap = 6;
constexpr float kGroupHeading = 30;

constexpr const char* kNotNamed = "Not named";
constexpr const char* kSearchPrompt = "Search gems by name, effect or condition";
constexpr const char* kGemsFound = " gems";
constexpr const char* kOneGemFound = " gem";

const MenuEntry* EntryWithId(const std::vector<MenuEntry>& entries, const std::string& id)
{
	const auto found = std::find_if(entries.begin(), entries.end(), [&](const MenuEntry& e) { return e.id == id; });
	return found == entries.end() ? nullptr : &*found;
}

// Focus is an outline, drawn last over a card's or a row's ground (v2::CardGround: the hover's where the pointer is).
void FocusOutline(ImDrawList* draw, v2::Box box, bool focused)
{
	if (focused) v2::Focus(draw, box.min, box.max, false);
}

// A plus, `side` square at `at`: the mark of a set still to build.
void Plus(ImDrawList* draw, ImVec2 at, float side)
{
	const float s = S(), mid = side * .5f, arm = side * .28f, thick = 3 * s;
	const ImU32 ink = v2::Colors().text;
	draw->AddLine(ImVec2(at.x + mid - arm, at.y + mid), ImVec2(at.x + mid + arm, at.y + mid), ink, thick);
	draw->AddLine(ImVec2(at.x + mid, at.y + mid - arm), ImVec2(at.x + mid, at.y + mid + arm), ink, thick);
}

// A Gems page card: its three places spread along the top (a gem's category icon, the empty slot where it has none, a
// plus on + New set), as large as the card's width and height leave them; its name under them, over "In use" on the set
// the room match takes; a set the table refuses dimmed.
void DrawCard(ImDrawList* draw, const gemchoice::Card& card, v2::Box b, bool focused, bool hovered)
{
	const float s = S(), pad = kCardPad * s, gap = kIconGap * s;
	const auto& colours = v2::Colors();
	const float icon = std::floor((std::min)({kLargestIcon * s, (b.W() - 2 * pad - 2 * gap) / 3,
		b.H() - (2 * kCardPad + kIconGap + kCaptionText) * s}));
	const float step = (b.W() - 2 * pad - icon) / (gempages::kPlaces - 1);
	v2::CardGround(draw, b, false, hovered);
	const ImVec2 top(b.min.x + pad, b.min.y + pad);
	if (card.kind == gemchoice::CardKind::NewSet) Plus(draw, top, icon);
	else
		for (int place = 0; place < gempages::kPlaces; ++place) {
			const ImVec2 at(top.x + static_cast<float>(place) * step, top.y);
			if (const gems::GemRecord* gem = gems::Find(card.unit[static_cast<std::size_t>(place)])) pieces::Picture(draw, pieces::IconOf(*gem), at, icon);
			else pieces::EmptySlot(draw, at, icon);
		}
	// The caption under the icons: the name from its top, on two lines where it needs them (one over "In use").
	v2::Box caption{ImVec2(b.min.x + pad, top.y + icon + gap), ImVec2(b.max.x - pad, b.max.y - pad)};
	if (card.equipped) {
		const v2::Box badge = v2::CutBottom(caption, pieces::BadgeHeight(kBadgeText * s), 4 * s);
		pieces::CheckBadge(draw, badge.min, pieces::kInUse, kBadgeText * s);
	}
	const float size = kCardName * s;
	const float need = ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, caption.W(), card.name.c_str()).y;
	pieces::BoxText(draw, v2::CutTop(caption, (std::min)(need, caption.H())), card.name, size, colours.text, ImGui::GetFont());
	if (card.refusal) pieces::Dimmed(draw, b);
	FocusOutline(draw, b, focused);
}

// Name's row: its label, and the set's name (or that it has none).
void DrawNameRow(ImDrawList* draw, v2::Box b, const MenuEntry& row, bool focused, bool hovered)
{
	const float s = S(), pad = kCardPad * s;
	const auto& colours = v2::Colors();
	v2::CardGround(draw, b, false, hovered);
	pieces::BoxText(draw, {ImVec2(b.min.x + pad, b.min.y), ImVec2(b.min.x + kLabelColumn * s, b.max.y)}, row.label, 15 * s, colours.muted, ImGui::GetFont());
	const v2::Box value{ImVec2(b.min.x + kLabelColumn * s, b.min.y), ImVec2(b.max.x - pad, b.max.y)};
	if (row.value.empty()) pieces::BoxText(draw, value, kNotNamed, 20 * s, colours.muted, ImGui::GetFont());
	else pieces::BoxText(draw, value, row.value, 20 * s, colours.text, sf4e::ui::HeadingFont());
	FocusOutline(draw, b, focused);
}

// A place's row: "Gem 1", the gem's icon (the empty slot for none), its name over what the row says of it.
void DrawPlaceRow(ImDrawList* draw, v2::Box b, const MenuEntry& row, const GemSet& set, bool focused, bool hovered)
{
	const float s = S(), pad = kCardPad * s;
	const auto& colours = v2::Colors();
	v2::CardGround(draw, b, false, hovered);
	pieces::BoxText(draw, {ImVec2(b.min.x + pad, b.min.y), ImVec2(b.min.x + kLabelColumn * s, b.max.y)}, row.label, 15 * s, colours.muted, ImGui::GetFont());
	const float icon = std::floor((std::min)(64 * s, b.H() - 2 * pad)), x = b.min.x + kLabelColumn * s;
	const ImVec2 at(x, b.min.y + (b.H() - icon) * .5f);
	if (const gems::GemRecord* gem = gems::Find(gempages::GemAt(set, static_cast<int>(row.key)))) pieces::Picture(draw, pieces::IconOf(*gem), at, icon);
	else pieces::EmptySlot(draw, at, icon);
	const float left = x + icon + 16 * s, middle = b.min.y + b.H() * .5f;
	pieces::BoxText(draw, {ImVec2(left, b.min.y + 6 * s), ImVec2(b.max.x - pad, middle)}, row.value, 20 * s, colours.text, sf4e::ui::HeadingFont());
	pieces::BoxText(draw, {ImVec2(left, middle), ImVec2(b.max.x - pad, b.max.y - 6 * s)}, row.detail, 16 * s, colours.muted, ImGui::GetFont());
	if (!row.enabled) pieces::Dimmed(draw, b);
	FocusOutline(draw, b, focused);
}

// The search field: what the list follows (the draft while it is typed), else what to type; how many gems it finds.
void DrawSearchField(ImDrawList* draw, v2::Box b, std::string_view query, std::size_t found, bool focused, bool hovered)
{
	const float s = S(), pad = 16 * s, lens = 9 * s;
	const auto& colours = v2::Colors();
	v2::Ground(draw, b.min, b.max, hovered ? colours.hover : colours.frame, v2::Corner());
	v2::Edge(draw, b.min, b.max, colours.border, v2::Corner(), sf4e::ui::Hairline());
	const ImVec2 centre(b.min.x + pad + lens, b.min.y + b.H() * .5f - 2 * s);
	draw->AddCircle(centre, lens, colours.muted, 0, 2 * s);
	draw->AddLine(ImVec2(centre.x + lens * .7f, centre.y + lens * .7f), ImVec2(centre.x + lens * 1.5f, centre.y + lens * 1.5f), colours.muted, 2 * s);
	const std::string count = std::to_string(found) + (found == 1 ? kOneGemFound : kGemsFound);
	const float countWidth = ImGui::GetFont()->CalcTextSizeA(15 * s, FLT_MAX, 0, count.c_str()).x;
	const float left = b.min.x + pad + 2 * lens + 14 * s;
	const v2::Box words{ImVec2(left, b.min.y), ImVec2(b.max.x - pad - countWidth - 16 * s, b.max.y)};
	if (query.empty()) pieces::BoxText(draw, words, kSearchPrompt, 18 * s, colours.muted, ImGui::GetFont());
	else pieces::BoxText(draw, words, std::string(query), 18 * s, colours.text, ImGui::GetFont());
	pieces::BoxText(draw, {ImVec2(b.max.x - pad - countWidth, b.min.y), ImVec2(b.max.x - pad, b.max.y)}, count, 15 * s, colours.muted, ImGui::GetFont());
	FocusOutline(draw, b, focused);
}

// A list row: the gem's icon, its name, what it does, what sets it off; Empty's row the empty slot and what it does.
void DrawGemRow(ImDrawList* draw, v2::Box b, const MenuEntry& row, const gempages::ListedGem* gem, bool focused, bool hovered)
{
	const float s = S(), pad = kCardPad * s, icon = kRowIcon * s, gap = 16 * s;
	const auto& colours = v2::Colors();
	v2::CardGround(draw, b, false, hovered);
	const ImVec2 at(b.min.x + pad, b.min.y + (b.H() - icon) * .5f);
	if (const gems::GemRecord* record = gem ? gems::Find(gem->id) : nullptr) pieces::Picture(draw, pieces::IconOf(*record), at, icon);
	else pieces::EmptySlot(draw, at, icon);
	const float left = at.x + icon + gap, across = b.max.x - pad - left - 2 * gap;
	const float name = std::floor(across * .28f), effect = std::floor(across * .36f);
	const auto column = [&](float x, float width) { return v2::Box{ImVec2(x, b.min.y + 4 * s), ImVec2(x + width, b.max.y - 4 * s)}; };
	pieces::BoxText(draw, column(left, name), row.label, 18 * s, colours.text, sf4e::ui::HeadingFont());
	pieces::BoxText(draw, column(left + name + gap, effect), gem ? gem->effect : row.detail, 16 * s, colours.text, ImGui::GetFont());
	if (gem) pieces::BoxText(draw, column(left + name + effect + 2 * gap, across - name - effect), gem->condition, 16 * s, colours.muted, ImGui::GetFont());
	if (!row.enabled) pieces::Dimmed(draw, b);
	FocusOutline(draw, b, focused);
}

// The list's scroll keeps the focus in sight: a focus moved by the pad or keys (or a list just opened) scrolls to it; a
// focus the wheel scrolled out of sight moves to the nearest row in sight. The pointer's focus leaves the scroll alone.
// `boxes` are the rows' (entries from 1 on) as drawn this frame, in this scroll's window.
void KeepFocusInSight(MenuNavigation& nav, const std::vector<MenuEntry>& entries, const std::vector<v2::Box>& boxes)
{
	const ImGuiID key = ImGui::GetID("focus");
	ImGuiStorage* storage = ImGui::GetStateStorage();
	const int last = ImGui::IsWindowAppearing() ? -1 : storage->GetInt(key, -1);
	const auto found = std::find_if(entries.begin() + 1, entries.end(), [&](const MenuEntry& e) { return e.id == nav.Focus(); });
	const int focus = found == entries.end() ? -1 : static_cast<int>(found - entries.begin()) - 1;
	storage->SetInt(key, focus);
	if (focus < 0 || nav.Pointed()) return;
	const float top = ImGui::GetWindowPos().y, bottom = top + ImGui::GetWindowSize().y, margin = kListGap * S();
	const v2::Box& at = boxes[static_cast<std::size_t>(focus)];
	const bool inSight = at.min.y >= top && at.max.y <= bottom;
	if (focus != last) {
		if (!inSight) ImGui::SetScrollY(ImGui::GetScrollY() + (at.min.y < top ? at.min.y - top - margin : at.max.y - bottom + margin));
		return;
	}
	if (inSight) return;
	const auto nearest = std::min_element(boxes.begin(), boxes.end(), [&](const v2::Box& a, const v2::Box& b) {
		const auto distance = [&](const v2::Box& box) {
			const bool seen = box.min.y >= top && box.max.y <= bottom;
			return seen ? std::fabs(box.min.y - at.min.y) : FLT_MAX;
		};
		return distance(a) < distance(b);
	});
	if (nearest->min.y >= top && nearest->max.y <= bottom) nav.Focus(entries[static_cast<std::size_t>(nearest - boxes.begin()) + 1].id, entries);
}

} // namespace

void DrawChoiceCards(const std::vector<MenuEntry>& entries, MenuNavigation& nav, MenuAction& action, float height,
	const std::vector<gemchoice::Card>& cards)
{
	const float s = S(), gap = kCardGap * s;
	ImDrawList* draw = ImGui::GetWindowDrawList();
	const pieces::GemBody body = pieces::LayOutGemBody(height);
	v2::Box room = body.main;
	const v2::Box button = v2::CutBottom(room, kButtonHeight * s, 16 * s);
	const sf4e::ui::GalleryGrid grid = sf4e::ui::FitGallery(cards.size(), room.W(), room.H(), gap, kCardIconShare, kCardCaption * s,
		kNarrowestCard * s, kWidestCard * s);
	// The columns share the whole width: where the fit is bound by the height, the cards grow wider, not taller.
	const std::size_t across = static_cast<std::size_t>((std::max)(1, grid.columns));
	const float wide = std::floor((room.W() - gap * static_cast<float>(across - 1)) / static_cast<float>(across));
	for (std::size_t n = 0; n < cards.size(); ++n) {
		const ImVec2 at(room.min.x + static_cast<float>(n % across) * (wide + gap), room.min.y + static_cast<float>(n / across) * (grid.height + gap));
		const v2::Box b{at, ImVec2(at.x + wide, at.y + grid.height)};
		const bool hovered = sf4e::ui::PressEntry(nav, entries, entries[n], b, action).hovered;
		DrawCard(draw, cards[n], b, entries[n].id == nav.Focus(), hovered);
	}
	const MenuEntry& copy = entries.back();
	const v2::Box copyBox{button.min, ImVec2((std::min)(button.max.x, button.min.x + kButtonWidth * s), button.max.y)};
	const bool hovered = sf4e::ui::PressEntry(nav, entries, copy, copyBox, action).hovered;
	v2::Button(draw, copyBox, copy.label, v2::ButtonKind::Secondary, copy.id == nav.Focus(), hovered, copy.enabled);
	if (const MenuEntry* focused = EntryWithId(entries, nav.Focus())) pieces::DrawChoicePane(draw, body.pane, *focused, gemchoice::CardWithId(cards, focused->id));
	pieces::EndGemBody(body);
}

void DrawSetPage(const std::vector<MenuEntry>& entries, MenuNavigation& nav, MenuAction& action, float height,
	const gempages::Editing& editing, const GemSet& set)
{
	const float s = S(), gap = kRowGap * s;
	ImDrawList* draw = ImGui::GetWindowDrawList();
	const pieces::GemBody body = pieces::LayOutGemBody(height);
	v2::Box room = body.main;
	const float places = room.H() - kNameRow * s - kButtonHeight * s - 4 * gap;
	const float place = std::floor(std::clamp(places / gempages::kPlaces, kPlaceShortest * s, kPlaceTallest * s));
	const auto row = [&](const MenuEntry& entry, float tall) {
		const v2::Box b = v2::CutTop(room, tall, gap);
		return std::pair{b, sf4e::ui::PressEntry(nav, entries, entry, b, action).hovered};
	};
	for (const MenuEntry& entry : entries) {
		const bool focused = entry.id == nav.Focus();
		if (entry.id == gempages::kNameRow) {
			const auto [b, hovered] = row(entry, kNameRow * s);
			DrawNameRow(draw, b, entry, focused, hovered);
		} else if (gempages::PlaceOfRow(entry.id)) {
			const auto [b, hovered] = row(entry, place);
			DrawPlaceRow(draw, b, entry, set, focused, hovered);
		}
	}
	// Done and Clear this set side by side under the places.
	v2::Box buttons = v2::CutTop(room, kButtonHeight * s, gap);
	for (const auto& [id, kind] : {std::pair{gempages::kDoneRow, v2::ButtonKind::Primary}, std::pair{gempages::kClearRow, v2::ButtonKind::Secondary}}) {
		const MenuEntry* entry = EntryWithId(entries, id);
		if (!entry) continue;
		const v2::Box b = v2::CutLeft(buttons, kActionWidth * s, 12 * s);
		const bool hovered = sf4e::ui::PressEntry(nav, entries, *entry, b, action).hovered;
		v2::Button(draw, b, entry->label, kind, entry->id == nav.Focus(), hovered, entry->enabled);
	}
	pieces::DrawSetPane(draw, body.pane, editing, set);
	pieces::EndGemBody(body);
}

void DrawListPage(const std::vector<MenuEntry>& entries, MenuNavigation& nav, MenuAction& action, float height, const ListView& view)
{
	const float s = S();
	ImDrawList* draw = ImGui::GetWindowDrawList();
	const pieces::GemBody body = pieces::LayOutGemBody(height);
	v2::Box room = body.main;
	// The search, first of the entries; then Empty and the gems.
	const MenuEntry& search = entries.front();
	const v2::Box field = v2::CutTop(room, kSearchHeight * s, 12 * s);
	const bool searchHovered = sf4e::ui::PressEntry(nav, entries, search, field, action).hovered;
	DrawSearchField(draw, field, view.query, entries.size() - 2, search.id == nav.Focus(), searchHovered);

	ImGui::SetCursorScreenPos(room.min);
	ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
	ImGui::BeginChild("gem-rows", ImVec2(room.W(), room.H()), 0, ImGuiWindowFlags_NoNavInputs);
	// Another search starts the rows from their top.
	const ImGuiID searched = ImGui::GetID("query");
	const int query = static_cast<int>(ImGui::GetID(view.query.c_str()));
	if (ImGui::GetStateStorage()->GetInt(searched) != query) {
		ImGui::GetStateStorage()->SetInt(searched, query);
		ImGui::SetScrollY(0);
	}
	ImDrawList* rows = ImGui::GetWindowDrawList();
	const ImVec2 origin = ImGui::GetCursorScreenPos();
	const float width = ImGui::GetContentRegionAvail().x, tall = kListRow * s;
	float y = origin.y;
	std::vector<v2::Box> boxes;
	boxes.reserve(entries.size() - 1);
	for (std::size_t n = 1; n < entries.size(); ++n) {
		const MenuEntry& entry = entries[n];
		// In All, each category under its name.
		if (!view.editing.category && !entry.group.empty() && entry.group != entries[n - 1].group) {
			v2::SectionHeading(rows, ImVec2(origin.x + 2 * s, y + 8 * s), v2::Capitals(entry.group));
			y += kGroupHeading * s;
		}
		const v2::Box b{ImVec2(origin.x, y), ImVec2(origin.x + width, y + tall)};
		boxes.push_back(b);
		y += tall + kListGap * s;
		const bool hovered = sf4e::ui::PressEntry(nav, entries, entry, b, action).hovered;
		if (!ImGui::IsRectVisible(b.min, b.max)) continue;
		const std::optional<std::uint16_t> id = gempages::GemOfCard(entry.id);
		const gempages::ListedGem* gem = id ? gempages::ListedOf(view.listed, *id) : nullptr;
		DrawGemRow(rows, b, entry, gem, entry.id == nav.Focus(), hovered);
	}
	ImGui::SetCursorScreenPos(ImVec2(origin.x, y));
	ImGui::Dummy(ImVec2(width, 0));
	KeepFocusInSight(nav, entries, boxes);
	ImGui::EndChild();
	ImGui::PopStyleColor();

	if (const MenuEntry* focused = EntryWithId(entries, nav.Focus())) pieces::DrawListPane(draw, body.pane, view, *focused);
	pieces::EndGemBody(body);
}

} // namespace sfxte::gemdraw
