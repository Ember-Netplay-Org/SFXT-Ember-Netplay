#include "RoomScreen.hxx"
#include <common/Localization.hxx>
#include <ui/GameMenu.hxx>
#include <ui/MenuPresentation.hxx>
#include <ui/MenuRows.hxx>
#include <ui/RoomCards.hxx>
#include <ui/Theme.hxx>
#include <ui/V2.hxx>
#include <imgui.h>
#include <algorithm>
#include <cfloat>
#include <iterator>

namespace sfxt { namespace ui {
using namespace sf4e::ui;
namespace {
// ponytail: every fighter gets the same costumes and colours until the game's table says what each has.
constexpr int Costumes = 2, Colours = 10, GemSlots = 5;
const char* const Dot = " \xC2\xB7 ";

std::string NameOf(const std::vector<RosterEntry>& roster, const std::string& code) {
    for (const auto& r : roster) if (r.code == code) return r.name;
    return code;
}
// An edge keeps the focus where it is, rather than the list's next row; adjustable rows keep Left and Right for their value.
void Link(MenuEntry& e, std::string left, std::string right, std::string up, std::string down) {
    if (!e.adjustable) { e.left = left.empty() ? e.id : left; e.right = right.empty() ? e.id : right; }
    e.up = up.empty() ? e.id : up; e.down = down.empty() ? e.id : down;
}
// A fighter's placeholder portrait: its role, code, name, costume and colour (no art yet).
void FighterTile(ImDrawList* d, v2::Box b, const Fighter& f, const std::vector<RosterEntry>& roster, const char* role) {
    const float s = Scale();
    const auto& c = v2::Colors();
    d->AddRectFilled(b.min, b.max, c.button, 4 * s);
    d->AddRect(b.min, b.max, v2::color::Alpha(c.border, .6f), 4 * s, 0, s);
    const v2::Box in = v2::Inset(b, 8 * s, 6 * s);
    float y = in.min.y;
    v2::Text(d, {in.min.x, y}, in.W(), role, 12 * s, c.muted, HeadingFont(), true); y += 17 * s;
    const bool none = f.chara.empty();
    v2::Text(d, {in.min.x, y}, in.W(), none ? "?" : f.chara, 26 * s, none ? c.muted : c.text, HeadingFont(), true); y += 30 * s;
    v2::Text(d, {in.min.x, y}, in.W(), none ? "No pick" : NameOf(roster, f.chara), 14 * s, c.text, nullptr, true); y += 19 * s;
    if (none) return;
    v2::Text(d, {in.min.x, y}, in.W(), "Costume " + std::to_string(f.costume + 1), 12 * s, c.muted, nullptr, true); y += 16 * s;
    v2::Text(d, {in.min.x, y}, in.W(), "Colour " + std::to_string(f.colour + 1), 12 * s, c.muted, nullptr, true);
}
// The window, its header and the hint bar's box; returns the body.
v2::Box Frame(const char* title, const char* eyebrow, const std::vector<v2::HeaderChip>& chips, v2::Box& bar) {
    const float s = Scale();
    const auto win = ImGui::GetWindowPos(), size = ImGui::GetWindowSize();
    const bool narrow = v2::Narrow(size.x, s);
    v2::Box screen{win, ImVec2(win.x + size.x, win.y + size.y)};
    bar = v2::CutBottom(screen, (narrow ? 48 : 56) * s, 16 * s);
    const float side = v2::SideMargin(size.x, s);
    v2::Box content{ImVec2(screen.min.x + side, screen.min.y + v2::Pad(size.x, s)), ImVec2(screen.max.x - side, screen.max.y)};
    ImGui::SetCursorScreenPos(content.min);
    ImGui::BeginGroup();
    v2::Header(title, eyebrow, chips);
    ImGui::EndGroup();
    content.min.y = ImGui::GetCursorScreenPos().y + 8 * s;
    return content;
}
// The hint bar for the focused row: Select, Back (`back`), Adjust; a pressed hint acts as its button.
void Hints(v2::Box bar, MenuNavigation& nav, const std::vector<MenuEntry>& rows, MenuAction& action, const char* back, const std::string& status, ImU32 tone) {
    const auto focused = std::find_if(rows.begin(), rows.end(), [&](const MenuEntry& e) { return e.id == nav.Focus(); });
    std::vector<v2::Hint> hints;
    std::vector<int> does;  // 1 Select, 2 Back
    // Value rows step on Left/Right only.
    if (const char* label = focused != rows.end() ? MenuPrimaryHint(&*focused) : nullptr) { hints.push_back({MenuSelectGlyph(), label}); does.push_back(1); }
    if (back) { hints.push_back({MenuBackGlyph(), back}); does.push_back(2); }
    if (focused != rows.end() && focused->enabled && focused->adjustable) { hints.push_back({KeyboardPrompts() ? "keys-horizontal" : "horizontal", "Change"}); does.push_back(0); }
    const int hit = v2::HintBar(bar, hints, status, tone);
    if (hit >= 0 && hit < static_cast<int>(does.size())) {
        if (does[hit] == 1) action = nav.Choose(rows);
        else if (does[hit] == 2) action = nav.Return();
    }
}
// A value row on a panel: its ground, words and focus marks. One layout (the board's) feeds the press and the
// drawing, so a click on the value's arrows steps what is drawn there.
void ValueRow(ImDrawList* d, MenuNavigation& nav, const std::vector<MenuEntry>& rows, const MenuEntry& e, v2::Box b, MenuAction& action) {
    const MenuRowLayout layout = LayOutBoardRow(e, b.min, b.W());
    const bool hovered = PressEntry(nav, rows, e, b, action, false, layout).hovered, focused = e.id == nav.Focus();
    v2::RowGround(d, b, focused, hovered);
    DrawMenuRow(d, e, layout, e.enabled);
    if (focused) v2::Focus(d, b.min, b.max);
}
void ButtonRow(ImDrawList* d, MenuNavigation& nav, const std::vector<MenuEntry>& rows, const MenuEntry& e, v2::Box b, MenuAction& action, v2::ButtonKind kind) {
    const bool hovered = PressEntry(nav, rows, e, b, action).hovered;
    v2::Button(d, b, e.label, kind, e.id == nav.Focus(), hovered, e.enabled);
}
const MenuEntry& Find(const std::vector<MenuEntry>& rows, const std::string& id) {
    return *std::find_if(rows.begin(), rows.end(), [&](const MenuEntry& e) { return e.id == id; });
}
// A window over the whole viewport on the board's ground; the caller ends it.
void BeginScreen(const char* name) {
    const auto* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->Pos);
    ImGui::SetNextWindowSize(vp->Size);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, v2::BoardGround(false));
    // The side margins as padding, so the header's chips end where the content does.
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(v2::SideMargin(vp->Size.x, Scale()), 0));
    ImGui::Begin(name, nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNav);
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}
// A member's ping as Ember's room cards show it (LatencyMarkFor): the estimate in its band's tone, "..." while
// measured. The band is the model's (native::PingOf), so the colour and the tests agree on one set of limits.
LatencyMark Latency(const NativeMember& m) {
    LatencyMark mark;
    if (m.ping == PingBand::Measuring) { mark.text = "..."; mark.tip = "Measuring the ping"; }
    if (m.ping == PingBand::Good || m.ping == PingBand::Fair || m.ping == PingBand::Poor) {
        mark.text = mark.routed = std::to_string(m.rttMs) + " ms";
        mark.tip = "Round trip to this member, as the bridge measures it";
        mark.color = ImGui::ColorConvertFloat4ToU32(ToneColor(m.ping == PingBand::Good ? Tone::Success : m.ping == PingBand::Fair ? Tone::Pending : Tone::Error));
    }
    return mark;
}
}

const std::vector<RosterEntry>& DefaultRoster() {
    // The 50 playable codes of the PC game's character table (its strings in the exe), Street Fighter first.
    static const std::vector<RosterEntry> roster = {
        {"RYU", "Ryu"}, {"KEN", "Ken"}, {"CNL", "Chun-Li"}, {"GUL", "Guile"}, {"ABL", "Abel"}, {"CMY", "Cammy"}, {"DSM", "Dhalsim"},
        {"RFS", "Rufus"}, {"SGT", "Sagat"}, {"VEG", "M. Bison"}, {"BLR", "Vega"}, {"BSN", "Balrog"}, {"GKI", "Akuma"}, {"JRI", "Juri"},
        {"HUG", "Hugo"}, {"PSN", "Poison"}, {"RLN", "Rolento"}, {"ZGF", "Zangief"}, {"IBK", "Ibuki"}, {"DDL", "Dudley"}, {"ELN", "Elena"},
        {"CDY", "Cody"}, {"GUY", "Guy"}, {"BLK", "Blanka"}, {"SKR", "Sakura"},
        {"KAZ", "Kazuya"}, {"NIN", "Nina"}, {"KIN", "King"}, {"MAR", "Marduk"}, {"HWO", "Hwoarang"}, {"STE", "Steve"}, {"JUL", "Julia"},
        {"BOB", "Bob"}, {"YOS", "Yoshimitsu"}, {"RAV", "Raven"}, {"KUM", "Kuma"}, {"HEI", "Heihachi"}, {"ASK", "Asuka"}, {"LIL", "Lili"},
        {"LAW", "Law"}, {"PAU", "Paul"}, {"OGR", "Ogre"}, {"JIN", "Jin"}, {"XIA", "Xiaoyu"}, {"BRY", "Bryan"}, {"JAC", "Jack-X"},
        {"CHR", "Christie"}, {"LEI", "Lei"}, {"LRS", "Lars"}, {"ALS", "Alisa"}};
    return roster;
}

const std::vector<RosterEntry>& RosterWith(std::uint8_t guests) {
    // The PS3/Vita guests (Complete PC Fix v1.2's data, the sidecar's patches), in guests::Guest order.
    static const RosterEntry kGuests[] = {{"MGM", "Mega Man"}, {"PCM", "Pac-Man"}, {"WHC", "Toro"}, {"BLC", "Kuro"}, {"CMG", "Cole"}};
    static std::uint8_t built = 0;
    static std::vector<RosterEntry> roster = DefaultRoster();
    if (built != guests) {
        roster = DefaultRoster();
        for (int g = 0; g < 5; ++g)
            if (guests >> g & 1) roster.push_back(kGuests[g]);
        built = guests;
    }
    return roster;
}

bool OneCostume(const std::string& code) {
    for (const char* g : {"MGM", "PCM", "WHC", "BLC", "CMG"})
        if (code == g) return true;
    return false;
}

void UseLook() {
    // Ember's palette with red for its orange: the accent, its light, and the grounds it tints (hue turned, lightness kept).
    auto red = v2::Colors();
    red.button = IM_COL32(56, 37, 36, 255); red.header = IM_COL32(58, 32, 31, 255); red.hover = IM_COL32(89, 45, 43, 255);
    red.border = IM_COL32(68, 50, 49, 255); red.accent = IM_COL32(255, 85, 85, 255); red.accentLight = IM_COL32(255, 120, 104, 255);
    v2::SetPalette(red);
}

void RoomScreen::OpenPicker(int seat, const Pick& pick) {
    seat_ = seat; slot_ = 0; pick_ = pick;
    nav_.Push("team");
}

std::vector<Action> RoomScreen::Draw(const RoomView& view, const std::vector<RosterEntry>& roster, const std::vector<std::string>& stages) {
    std::vector<Action> out;
    BeginScreen("SFxT room");
    // The picker closes when its seat is no longer this player's (stood up, room gone).
    if (nav_.Screen() == "team" && (seat_ < 0 || !view.seats[seat_].local || view.phase != Phase::Lobby)) nav_.Return();
    if (nav_.Screen() == "team") DrawPicker(view, roster, out);
    else if (nav_.Screen() == "browse") DrawBrowse(nav_, view.rooms, view.listing, view.version, out);
    else DrawRoom(view, roster, stages, out);
    ImGui::End();
    return out;
}

void RoomScreen::DrawRoom(const RoomView& view, const std::vector<RosterEntry>& roster, const std::vector<std::string>& stages, std::vector<Action>& out) {
    const float s = Scale();
    const auto& c = v2::Colors();
    auto* d = ImGui::GetWindowDrawList();
    const bool lobby = view.phase == Phase::Lobby, joined = view.isHost || !view.ticket.empty();
    int mine = -1;
    for (int i = 0; i < 4; ++i) if (view.seats[i].occupied && view.seats[i].local) mine = i;
    // Start once every seated player is ready and on the host's game, two at least.
    int seated = 0, ready = 0;
    bool allReady = true;
    for (const auto& seat : view.seats) if (seat.occupied) { ++seated; ready += seat.ready; allReady &= seat.ready && seat.mismatch.empty(); }
    const bool canStart = view.isHost && lobby && seated >= 2 && allReady;

    std::vector<v2::HeaderChip> chips;
    if (view.isHost) chips.push_back({"Host", c.accent});
    if (view.phase == Phase::Starting) chips.push_back({"Starting", c.ready});
    if (view.phase == Phase::InMatch) chips.push_back({"In match", c.live});
    v2::Box bar;
    const char* eyebrow = !joined ? "SFxT \xC2\xB7 Online" : view.isPublic ? "SFxT \xC2\xB7 Online \xC2\xB7 Public room" : "SFxT \xC2\xB7 Online \xC2\xB7 Private room";
    v2::Box body = Frame("Room", eyebrow, chips, bar);
    const bool narrow = v2::Narrow(ImGui::GetWindowWidth(), s);

    // The rows: the seats, the rules, this player's buttons and the ticket.
    std::vector<std::string> buttons;
    if (mine >= 0) buttons = {"ready", "team", "stand"};
    // Before a room: host one (Ready and the rest come with a seat), browse the public ones, or join by the ticket row.
    else if (!joined) buttons = {"host", "browse"};
    if (view.isHost) buttons.push_back("start");
    buttons.push_back("ticket");
    const bool rules = view.isHost && lobby;
    std::vector<MenuEntry> rows;
    // Seats as Ember's tables: P1 faces P2, and P3 faces P4 on the line under them. Seats follow the room's line,
    // so only this player's own seat is enabled (it opens the team picker).
    for (int i = 0; i < 4; ++i) {
        const auto& seat = view.seats[i];
        auto e = Row("seat-" + std::to_string(i), "P" + std::to_string(i + 1), {}, lobby && joined && !seat.locked && seat.local);
        e.hint = "Team";
        const bool top = i < 2;
        const std::string below = top && !view.seats[i + 2].locked ? "seat-" + std::to_string(i + 2) : buttons[0];
        Link(e, i % 2 ? "seat-" + std::to_string(i - 1) : "", i % 2 ? (narrow ? "" : "rounds") : "seat-" + std::to_string(i + 1),
            top ? "" : "seat-" + std::to_string(i - 2), below);
        rows.push_back(std::move(e));
    }
    // Rounds and Timer are information only: the room does not send rules yet, so the match plays the game's own
    // (EMBER_PORT open question 5). They stay focusable, as the way from the tables down to Stage.
    rows.push_back(InfoRow("rounds", "Rounds", std::to_string(view.rules.rounds), {}));
    Link(rows.back(), {}, {}, {}, "timer");
    rows.push_back(InfoRow("timer", "Timer", view.rules.timer ? std::to_string(view.rules.timer) : "Infinite", {}));
    Link(rows.back(), {}, {}, "rounds", "stage");
    rows.push_back(Value("stage", "Stage", view.stage.empty() ? "Random" : view.stage, {}, rules));
    Link(rows.back(), {}, {}, "timer", view.isHost ? "public" : "delay");
    if (view.isHost) {
        rows.push_back(Value("public", "Public", sf4e::loc::T(view.isPublic ? "common.on" : "common.off"), {}, lobby));
        Link(rows.back(), {}, {}, "stage", "delay");
    }
    // Each player's own, as in Ember: it delays only their inputs.
    rows.push_back(Value("delay", "Your delay", view.delay ? std::to_string(view.delay) + (view.delay > 1 ? " frames" : " frame") : "Auto", {}, lobby && joined));
    Link(rows.back(), {}, {}, view.isHost ? "public" : "stage", buttons.back());
    // A host whose code could not be stored shares its long ticket instead.
    const bool code = view.ticket.size() <= kShortCodeMax;
    for (std::size_t k = 0; k < buttons.size(); ++k) {
        const auto& id = buttons[k];
        const std::string label = id == "ready" ? (view.seats[mine].ready ? "Not ready" : "Ready") : id == "team" ? "Team" : id == "stand" ? "Leave seat" :
            id == "host" ? "Host a room" : id == "browse" ? "Browse rooms" : id == "start" ? "Start match" : !joined ? "Paste code and join" : code ? "Copy code" : "Copy ticket";
        auto e = Row(id, label, {}, id == "ticket" ? !joined || !view.ticket.empty() : lobby && (id != "start" || canStart));
        Link(e, k ? buttons[k - 1] : "", k + 1 < buttons.size() ? buttons[k + 1] : (narrow ? "" : "stage"), view.seats[2].locked ? "seat-0" : "seat-2", {});
        rows.push_back(std::move(e));
    }

    // Before joining, hosting and pasting a ticket are all there is to do.
    if (!joined && nav_.Focus() != "host" && nav_.Focus() != "browse" && nav_.Focus() != "ticket") nav_.Focus("host", rows);
    MenuAction action = nav_.Update(ReadMenuInput(), rows);
    // Back on the room itself hides it; the room stays joined.
    if (action.kind == MenuAction::Close || action.kind == MenuAction::Back) out.push_back({Action::Kind::Close});
    const auto& focus = nav_.Focus();

    // Ember's room (Room.dc.html): the tables and the room's buttons on the left; members over the rules on the right.
    v2::Box tables = body;
    const v2::Box column = narrow ? v2::Box{} : v2::CutRight(tables, (std::max)(320 * s, body.W() * .32f), 24 * s);
    const float headingWidth = v2::SectionHeading(d, tables.min, "Tables", c.muted);
    const std::string summary = std::to_string(seated) + " seated" + Dot + std::to_string(ready) + " ready";
    const float summaryWidth = ImGui::GetFont()->CalcTextSizeA(15 * s, FLT_MAX, 0, summary.c_str()).x;
    d->AddText(ImGui::GetFont(), 15 * s, ImVec2(tables.max.x - summaryWidth, tables.min.y), c.muted, summary.c_str());
    d->AddLine(ImVec2(tables.min.x + headingWidth + 12 * s, tables.min.y + 9 * s), ImVec2(tables.max.x - summaryWidth - 12 * s, tables.min.y + 9 * s), c.border, s);
    v2::CutTop(tables, 20 * s, 12 * s);

    // The buttons along the bottom, as many across as fit.
    const int across = (std::max)(2, (std::min)(static_cast<int>(buttons.size()), static_cast<int>(tables.W() / (170 * s))));
    const int lines = (static_cast<int>(buttons.size()) + across - 1) / across;
    const v2::Box buttonBox = v2::CutBottom(tables, (lines * 60 - 12) * s, 12 * s);
    const float bw = (buttonBox.W() - (across - 1) * 12 * s) / across;
    for (std::size_t k = 0; k < buttons.size(); ++k) {
        const ImVec2 at(buttonBox.min.x + (k % across) * (bw + 12 * s), buttonBox.min.y + (k / across) * 60 * s);
        const bool primary = buttons[k] == "host" || buttons[k] == (view.isHost && canStart ? "start" : "ready");
        ButtonRow(d, nav_, rows, Find(rows, buttons[k]), {at, ImVec2(at.x + bw, at.y + 48 * s)}, action, primary ? v2::ButtonKind::Primary : v2::ButtonKind::Secondary);
    }
    // The room's code over the buttons, or what to do before there is one.
    const v2::Box codeLine = v2::CutBottom(tables, 18 * s, 8 * s);
    v2::Text(d, codeLine.min, codeLine.W(), !joined ? "Host a room, browse the public ones, or paste a host's code." : (code ? "Room code  " : "Ticket  ") + view.ticket, 14 * s,
        joined ? c.text : c.muted);

    // A table line: the two seats facing across the middle, which names the line and holds VS.
    const float lineGap = 8 * s, mid = 96 * s, line = (std::min)(124 * s, (tables.H() - lineGap) / 2);
    for (int pair = 0; pair < 2; ++pair) {
        const v2::Box b{ImVec2(tables.min.x, tables.min.y + pair * (line + lineGap)), ImVec2(tables.max.x, tables.min.y + pair * (line + lineGap) + line)};
        const float half = (b.W() - mid) * .5f;
        for (int side = 0; side < 2; ++side) {
            const int i = pair * 2 + side;
            const auto& seat = view.seats[i];
            const auto& e = rows[i];
            const v2::Box h{ImVec2(b.min.x + side * (half + mid), b.min.y), ImVec2(b.min.x + side * (half + mid) + half, b.max.y)};
            const bool hovered = PressEntry(nav_, rows, e, h, action).hovered, focused = e.id == focus;
            if (seat.occupied && seat.ready && seat.mismatch.empty()) v2::Glow(d, h.min, h.max, c.ready, .35f, 12 * s, 4 * s);
            v2::CardGround(d, h, focused, hovered, seat.local);
            const v2::Box in = v2::Inset(h, 12 * s, 10 * s);
            if (!seat.occupied) {
                v2::Text(d, in.min, in.W(), e.label, 13 * s, c.muted, HeadingFont());
                v2::Text(d, ImVec2(in.min.x, in.min.y + 20 * s), in.W(), seat.locked ? "Locked" : "Open seat", 18 * s, c.muted, HeadingFont());
                const char* words = seat.locked ? "Opens with 2v2" : joined ? "Waiting for a player" : "Join a room to sit";
                v2::Text(d, ImVec2(in.min.x, in.max.y - 15 * s), in.W(), words, 13 * s, c.muted);
            } else {
                d->AddRect(h.min, h.max, c.accent, 4 * s, 0, s);
                const bool differs = !seat.mismatch.empty();
                const std::string chip = differs ? "Mismatch" : seat.ready ? "Ready" : "Not ready";
                const float chipWidth = v2::ChipWidth(chip);
                v2::Chip(d, ImVec2(in.max.x - chipWidth, in.min.y - 2 * s), chip, differs ? c.danger : seat.ready ? c.ready : c.muted);
                NoteUserText(seat.name);
                v2::TagView tag;
                tag.name = seat.name + (seat.local ? " (you)" : "");
                tag.status = e.label;
                v2::Tag(d, in.min, in.W() - chipWidth - 8 * s, tag, v2::TagSize::S);
                const auto& team = seat.pick.team;
                const std::string picks = team[0].chara.empty() ? "No team yet" : NameOf(roster, team[0].chara) + " / " + (team[1].chara.empty() ? "?" : NameOf(roster, team[1].chara));
                v2::Text(d, ImVec2(in.min.x, in.max.y - 38 * s), in.W(), picks, 16 * s, team[0].chara.empty() ? c.muted : c.text, HeadingFont());
                v2::Text(d, ImVec2(in.min.x, in.max.y - 15 * s), in.W(), differs ? seat.mismatch : seat.connection, 13 * s, differs ? c.danger : c.muted);
            }
            if (focused) v2::Focus(d, h.min, h.max);
        }
        const float x = b.min.x + half;
        v2::Text(d, ImVec2(x, b.min.y + 10 * s), mid, pair ? "2V2" : "TABLE 1", 12 * s, c.muted, HeadingFont(), true);
        if (view.seats[pair * 2].occupied || view.seats[pair * 2 + 1].occupied)
            v2::Chip(d, ImVec2(x + (mid - v2::ChipWidth("VS")) * .5f, b.min.y + line * .5f - 4 * s), "VS", c.accent);
    }

    if (!narrow) {
        // Members over the rules, each a panel, as the room's members over its chat.
        v2::Box membersBox = column;
        const v2::Box rulesBox = v2::CutBottom(membersBox, (std::min)(column.H() * .5f, (view.isHost ? 5 : 4) * 52 * s + 56 * s), 16 * s);
        v2::Box list = v2::Inset(v2::Panel(d, membersBox, "Members", std::to_string(seated).c_str()), 8 * s, 8 * s);
        for (int i = 0; i < 4 && list.H() >= 40 * s; ++i) {
            const auto& seat = view.seats[i];
            if (!seat.occupied) continue;
            const v2::Box r = v2::CutTop(list, 40 * s, 4 * s);
            v2::TagView tag;
            tag.name = seat.name + (seat.local ? " (you)" : "");
            tag.status = "P" + std::to_string(i + 1) + Dot + (seat.mismatch.empty() ? seat.ready ? "Ready" : "Not ready" : "Mismatch");
            v2::Tag(d, ImVec2(r.min.x + 8 * s, r.min.y + 8 * s), r.W() - 16 * s, tag, v2::TagSize::S);
        }
        if (!seated) v2::Text(d, ImVec2(list.min.x + 8 * s, list.min.y + 8 * s), list.W() - 16 * s, joined ? "No one has sat down yet." : "Not in a room.", 15 * s, c.muted);
        v2::Box rulesBody = v2::Inset(v2::Panel(d, rulesBox, "Rules", view.isHost ? "You set these" : "The host sets these"), 8 * s, 8 * s);
        const float ruleHeight = (std::min)(48 * s, rulesBody.H() / (view.isHost ? 5 : 4) - 4 * s);
        for (const char* id : {"rounds", "timer", "stage", "public", "delay"})
            if (id != std::string("public") || view.isHost) ValueRow(d, nav_, rows, Find(rows, id), v2::CutTop(rulesBody, ruleHeight, 4 * s), action);
    }

    Hints(bar, nav_, rows, action, "Back", view.status, view.phase == Phase::Lobby ? c.muted : c.ready);

    // What the rows did. Value rows step on Left/Right only.
    const auto step = [](const std::vector<int>& values, int now, int delta) {
        const auto at = std::find(values.begin(), values.end(), now);
        const int i = at == values.end() ? 0 : static_cast<int>(at - values.begin());
        return values[(std::max)(0, (std::min)(static_cast<int>(values.size()) - 1, i + delta))];
    };
    if (action.kind == MenuAction::Adjust && action.id == "delay") { Action a{Action::Kind::SetDelay}; a.delay = step({0, 1, 2, 3, 4, 5}, view.delay, action.delta); out.push_back(a); }
    if (action.kind == MenuAction::Adjust && action.id == "public") { Action a{Action::Kind::SetPublic}; a.ready = !view.isPublic; out.push_back(a); }
    if (action.kind == MenuAction::Adjust && action.id == "stage" && rules && !stages.empty()) {
        const auto at = std::find(stages.begin(), stages.end(), view.stage);
        const int i = at == stages.end() ? 0 : static_cast<int>(at - stages.begin());
        const int n = static_cast<int>(stages.size());
        out.push_back({Action::Kind::SetStage, -1, {}, {}, false, stages[((i + action.delta) % n + n) % n]});
    }
    if (action.kind != MenuAction::Activate) return;
    if (action.id.compare(0, 5, "seat-") == 0) {
        const int i = action.id[5] - '0';
        OpenPicker(i, view.seats[i].pick);
    } else if (action.id == "team") OpenPicker(mine, view.seats[mine].pick);
    else if (action.id == "ready") { Action a{Action::Kind::Ready, mine}; a.ready = !view.seats[mine].ready; out.push_back(a); }
    else if (action.id == "stand") out.push_back({Action::Kind::Stand, mine});
    else if (action.id == "start") out.push_back({Action::Kind::Start});
    // The room starts hosting on CopyTicket with no ticket yet, and copies the ticket once it has one.
    else if (action.id == "host") out.push_back({Action::Kind::CopyTicket});
    else if (action.id == "browse") { out.push_back({Action::Kind::Browse}); OpenBrowse(); }
    else if (action.id == "ticket" && joined) ImGui::SetClipboardText(view.ticket.c_str());
    else if (action.id == "ticket") { const char* text = ImGui::GetClipboardText(); out.push_back({Action::Kind::PasteTicket, -1, {}, {}, false, text ? text : ""}); }
}

void RoomScreen::DrawBrowse(MenuNavigation& nav, const std::vector<ListedRoom>& rooms, bool listing, const std::string& version, std::vector<Action>& out) {
    const float s = Scale();
    const auto& c = v2::Colors();
    auto* d = ImGui::GetWindowDrawList();
    v2::Box bar;
    v2::Box body = Frame("Public rooms", "Room \xC2\xB7 Browse", {}, bar);
    const int count = static_cast<int>(rooms.size());
    const auto room = [](int i) { return "room-" + std::to_string(i); };
    std::vector<MenuEntry> rows;
    rows.push_back(Row("refresh", listing ? "Refreshing..." : "Refresh", {}, !listing));
    Link(rows.back(), {}, {}, {}, count ? room(0) : "");
    for (int i = 0; i < count; ++i) {
        const auto& r = rooms[i];
        auto e = Row(room(i), (r.name.empty() ? "Unnamed room" : r.name) + (r.version == version ? "" : Dot + std::string("other version")), {}, r.players < r.capacity);
        e.value = std::to_string(r.players) + "/" + std::to_string(r.capacity);
        e.userText = true;
        e.hint = "Join";
        Link(e, {}, {}, i ? room(i - 1) : "refresh", i + 1 < count ? room(i + 1) : "");
        rows.push_back(std::move(e));
    }
    MenuAction action = nav.Update(ReadMenuInput(), rows);

    ButtonRow(d, nav, rows, rows[0], v2::CutLeft(v2::CutTop(body, 48 * s, 14 * s), 240 * s), action, v2::ButtonKind::Secondary);
    if (!count) v2::Text(d, body.min, body.W(), listing ? "Looking for rooms..." : "No public rooms right now.", 16 * s, c.muted);
    // ponytail: no scrolling; rooms past the screen's bottom are not drawn (still reachable with the pad).
    for (int i = 0; i < count && body.H() >= 48 * s; ++i) {
        NoteUserText(rooms[i].name);
        ValueRow(d, nav, rows, rows[1 + i], v2::CutTop(body, 48 * s, 4 * s), action);
    }
    Hints(bar, nav, rows, action, "Back", count ? std::to_string(count) + " open" : "", c.muted);

    if (action.kind != MenuAction::Activate) return;
    if (action.id == "refresh") out.push_back({Action::Kind::Browse});
    else if (action.id.compare(0, 5, "room-") == 0) {
        out.push_back({Action::Kind::PasteTicket, -1, {}, {}, false, rooms[std::stoi(action.id.substr(5))].code});
        nav.Return();
    }
}

std::vector<NativeAction> RoomScreen::DrawNative(const NativeRoomView& view) {
    std::vector<NativeAction> out;
    BeginScreen("SFxT online");
    if (online_.Screen() == "browse") {
        std::vector<Action> picked;
        DrawBrowse(online_, view.rooms, view.listing, view.version, picked);
        // The list's own words: Refresh lists again, a room joins by its code. DrawBrowse asks nothing else.
        for (const auto& a : picked) {
            if (a.kind == Action::Kind::Browse) out.push_back({NativeAction::Kind::Browse});
            else if (a.kind == Action::Kind::PasteTicket) out.push_back({NativeAction::Kind::Join, a.text});
        }
    } else DrawOnline(view, out);
    ImGui::End();
    return out;
}

void RoomScreen::DrawOnline(const NativeRoomView& view, std::vector<NativeAction>& out) {
    const float s = Scale();
    const auto& c = v2::Colors();
    auto* d = ImGui::GetWindowDrawList();
    const bool narrow = v2::Narrow(ImGui::GetWindowWidth(), s);
    const bool inRoom = view.phase == NativePhase::InRoom;

    std::vector<v2::HeaderChip> chips;
    if (view.isHost) chips.push_back({"Host", c.accent});
    if (view.isPublic) chips.push_back({"Public", c.ready});
    if (view.phase == NativePhase::Joining) chips.push_back({"Connecting", c.live});
    const char* eyebrow = view.hub ? "SFxT \xC2\xB7 Online \xC2\xB7 Hub" : !inRoom ? "SFxT \xC2\xB7 Online"
        : view.isPublic ? "SFxT \xC2\xB7 Online \xC2\xB7 Public room" : "SFxT \xC2\xB7 Online \xC2\xB7 Private room";
    v2::Box bar;
    v2::Box body = Frame(inRoom ? "Room" : "Online", eyebrow, chips, bar);

    // The buttons of this phase, top to bottom: a line each, so Up and Down walk them. A narrow room lays them across
    // one line under its code, to leave the members room; Left and Right then walk them too.
    const bool across = narrow && inRoom;
    std::vector<std::string> buttons;
    if (view.phase == NativePhase::Home) buttons = {"host", "join", "browse"};
    else if (!inRoom) { if (view.canLeave) buttons = {"leave"}; }
    else {
        buttons = {"continue"};
        if (!view.code.empty()) buttons.push_back("copy");
        if (view.isHost && !view.hub) buttons.push_back("public");
        if (view.canLeave) buttons.push_back("leave");
    }
    // A host whose code could not be stored shares its long ticket instead (as the forced room).
    const bool shortCode = view.code.size() <= kShortCodeMax;
    std::vector<MenuEntry> rows;
    for (std::size_t k = 0; k < buttons.size(); ++k) {
        const auto& id = buttons[k];
        MenuEntry e = id == "public" ? Value(id, "Public", sf4e::loc::T(view.isPublic ? "common.on" : "common.off"), {})
            : Row(id, id == "host" ? "Host a room" : id == "join" ? "Join by code" : id == "browse" ? "Public rooms" : id == "continue" ? "Continue"
                : id == "copy" ? (shortCode ? "Copy code" : "Copy ticket") : inRoom ? "Leave room" : "Cancel", {},
                  (id != "host" && id != "join") || view.canOpen);
        if (id == "join") e.hint = "Paste and join";
        const std::string before = k ? buttons[k - 1] : "", after = k + 1 < buttons.size() ? buttons[k + 1] : "";
        Link(e, across ? before : "", across ? after : "", before, after);
        rows.push_back(std::move(e));
    }
    if (view.phase != phase_ && !rows.empty()) online_.Focus(rows.front().id, rows);
    phase_ = view.phase;
    MenuAction action = online_.Update(ReadMenuInput(), rows);
    // Back hides the overlay; the room (and the bridge) stay.
    if (action.kind == MenuAction::Close || action.kind == MenuAction::Back) out.push_back({NativeAction::Kind::Close});

    // The buttons and the room's words in one column; the members (in a room) or how it works (before) beside it.
    v2::Box column = body;
    // Narrow, the members go under the room panel (they are what the room is for) and how it works is left out. The
    // panel's height: its title, the code (and two lines on why it is a ticket), the hint and the line of buttons.
    const float roomHeight = (52 + (view.code.empty() ? 0 : 66) + (view.codeNote.empty() ? 0 : 48) + 38 + 52) * s;
    const v2::Box side = !narrow ? v2::CutRight(column, (std::max)(360 * s, body.W() * .5f), 24 * s)
        : inRoom ? v2::CutBottom(column, (std::max)(0.f, column.H() - roomHeight - 16 * s), 16 * s) : v2::Box{};
    const auto drawButtons = [&](v2::Box& in) {
        const float gap = 10 * s, width = across ? (in.W() - gap * (rows.size() - 1)) / rows.size() : in.W();
        const v2::Box line = across ? v2::CutTop(in, 48 * s) : v2::Box{};
        for (std::size_t k = 0; k < rows.size(); ++k) {
            const auto& row = rows[k];
            const ImVec2 at(line.min.x + k * (width + gap), line.min.y);
            const v2::Box b = across ? v2::Box{at, ImVec2(at.x + width, line.max.y)} : v2::CutTop(in, 52 * s, gap);
            if (row.adjustable) ValueRow(d, online_, rows, row, b, action);
            else ButtonRow(d, online_, rows, row, b, action, row.id == "host" || row.id == "continue" ? v2::ButtonKind::Primary : v2::ButtonKind::Secondary);
        }
    };
    if (inRoom) {
        v2::Box panel = v2::Inset(v2::Panel(d, column, "Room", view.hub ? "Hub" : view.isHost ? "You host" : nullptr), 12 * s, 10 * s);
        if (!view.code.empty()) {
            v2::Text(d, panel.min, panel.W(), shortCode ? "Room code" : "Ticket", 13 * s, c.muted, HeadingFont());
            v2::CutTop(panel, 18 * s, 2 * s);
            v2::Text(d, panel.min, panel.W(), view.code, (shortCode ? 30 : 14) * s, c.text, HeadingFont());
            v2::CutTop(panel, (shortCode ? 36 : 20) * s, 10 * s);
            // A host's long ticket: the code service refused or did not answer (the bridge keeps asking).
            if (!view.codeNote.empty()) v2::CutTop(panel, v2::Paragraph(d, panel.min, panel.W(), view.codeNote, 13 * s, c.muted), 10 * s);
        }
        // What comes next is the game's: say it where the eye lands after the code.
        v2::Text(d, panel.min, panel.W(), view.hint, 17 * s, c.accent, HeadingFont());
        v2::CutTop(panel, 24 * s, 14 * s);
        drawButtons(panel);
    } else {
        v2::Box in = v2::CutLeft(column, (std::min)(column.W(), 420 * s));
        drawButtons(in);
        // Wrapped: an expiry reason or the bridge's error can run past the column.
        d->AddText(ImGui::GetFont(), 15 * s, in.min, view.canOpen ? c.muted : c.danger, view.status.c_str(), nullptr, in.W());
    }

    if (!narrow || inRoom) {
        if (inRoom) {
            const v2::Box list = v2::Inset(v2::Panel(d, side, "Members", (std::to_string(view.members.size()) + "/" + std::to_string(kMaxMembers)).c_str()), 8 * s, 8 * s);
            // Narrow, two columns of shorter rows, so all six fit under the room panel.
            const int columns = narrow ? 2 : 1;
            const float gap = 4 * s, height = (narrow ? 48 : 56) * s, width = (list.W() - gap * (columns - 1)) / columns;
            const int lines = (std::max)(1, static_cast<int>((list.H() + gap) / (height + gap)));
            for (std::size_t k = 0; k < view.members.size() && static_cast<int>(k) < lines * columns; ++k) {
                const auto& m = view.members[k];
                const ImVec2 at(list.min.x + (k % columns) * (width + gap), list.min.y + (k / columns) * (height + gap));
                const v2::Box r{at, ImVec2(at.x + width, at.y + height)};
                if (r.max.y > list.max.y) break;
                v2::RowGround(d, r, false, false);
                MemberCardView card;
                card.name = m.name;
                card.label = m.name + (m.self ? " (you)" : "");
                card.status = "Seat " + std::to_string(m.seat + 1) + (m.up ? "" : Dot + std::string("left"));
                card.latency = Latency(m);
                DrawMemberRow(card, r.min, r.max);
                if (m.host) v2::Chip(d, ImVec2(r.max.x - v2::ChipWidth("Host") - 14 * s, r.max.y - 26 * s), "Host", c.accent);
            }
        } else {
            v2::Box how = v2::Inset(v2::Panel(d, side, "How it works"), 12 * s, 10 * s);
            for (const char* line : {"1. Host a room, or join one by its code or from the public list.",
                                     "2. Everyone in the room shows here, up to six.",
                                     "3. Then open LIVE Battle > Online Battle > Endless: the game finds the room's host."}) {
                v2::Text(d, how.min, how.W(), line, 15 * s, c.text);
                v2::CutTop(how, 40 * s, 4 * s);
            }
        }
    }
    Hints(bar, online_, rows, action, "Back", inRoom ? view.status : "", view.phase == NativePhase::Joining ? c.live : c.muted);

    if (action.kind == MenuAction::Adjust && action.id == "public") out.push_back({NativeAction::Kind::SetPublic, {}, !view.isPublic});
    if (action.kind != MenuAction::Activate) return;
    if (action.id == "host") out.push_back({NativeAction::Kind::Host});
    else if (action.id == "join") { const char* text = ImGui::GetClipboardText(); out.push_back({NativeAction::Kind::Join, text ? text : ""}); }
    else if (action.id == "browse") { out.push_back({NativeAction::Kind::Browse}); online_.Push("browse"); }
    else if (action.id == "continue") out.push_back({NativeAction::Kind::Close});
    else if (action.id == "copy") ImGui::SetClipboardText(view.code.c_str());
    else if (action.id == "leave") out.push_back({NativeAction::Kind::Leave});
}

void RoomScreen::DrawPicker(const RoomView& view, const std::vector<RosterEntry>& roster, std::vector<Action>& out) {
    const float s = Scale();
    const auto& c = v2::Colors();
    auto* d = ImGui::GetWindowDrawList();
    v2::Box bar;
    const std::string eyebrow = "Room" + std::string(Dot) + "P" + std::to_string(seat_ + 1) + Dot + view.seats[seat_].name;
    v2::Box body = Frame("Team", eyebrow.c_str(), {}, bar);
    const bool narrow = v2::Narrow(ImGui::GetWindowWidth(), s);
    // The roster grid at the left, the slot's costume, colour and gems at the right.
    v2::Box side = narrow ? v2::Box{} : v2::CutRight(body, (std::min)(400 * s, body.W() * .36f), 24 * s);
    const v2::Box slots = v2::CutTop(body, 124 * s, 14 * s);
    const float gap = 6 * s, cellHeight = 44 * s;
    const int columns = (std::max)(4, static_cast<int>((body.W() + gap) / (84 * s + gap)));
    const int count = static_cast<int>(roster.size());

    std::vector<MenuEntry> rows;
    const auto chara = [](int i) { return "chara-" + std::to_string(i); };
    for (int t = 0; t < 2; ++t) {
        auto e = Row("slot-" + std::to_string(t), t ? "Partner" : "Point", {});
        e.hint = "Choose for " + e.label;
        Link(e, t ? "slot-0" : "", t ? (narrow ? "" : "costume") : "slot-1", {}, count ? chara(t ? (std::min)(count - 1, columns / 2) : 0) : "");
        rows.push_back(std::move(e));
    }
    for (int i = 0; i < count; ++i) {
        auto e = Row(chara(i), roster[i].name, {});
        e.hint = "Pick";
        e.valueHighlighted = roster[i].code == pick_.team[slot_].chara;
        Link(e, i % columns ? chara(i - 1) : "", i % columns < columns - 1 && i + 1 < count ? chara(i + 1) : "costume",
            i >= columns ? chara(i - columns) : (i % columns < columns / 2 ? "slot-0" : "slot-1"), i + columns < count ? chara(i + columns) : "");
        rows.push_back(std::move(e));
    }
    auto& f = pick_.team[slot_];
    rows.push_back(Value("costume", "Costume", std::to_string(f.costume + 1), {}));
    Link(rows.back(), {}, {}, "slot-1", "colour");
    rows.push_back(Value("colour", "Colour", std::to_string(f.colour + 1), {}));
    Link(rows.back(), {}, {}, "costume", "gem-0");
    for (int g = 0; g < GemSlots; ++g) {
        rows.push_back(Value("gem-" + std::to_string(g), "Gem " + std::to_string(g + 1), f.gems[g] == NoGem ? "None" : std::to_string(f.gems[g]), {}));
        Link(rows.back(), {}, {}, g ? "gem-" + std::to_string(g - 1) : "colour", g + 1 < GemSlots ? "gem-" + std::to_string(g + 1) : "done");
    }
    rows.push_back(Row("done", "Done", {}));
    rows.back().hint = "Save team";
    Link(rows.back(), count ? chara((std::min)(count - 1, columns - 1)) : "", {}, "gem-4", {});

    MenuAction action = nav_.Update(ReadMenuInput(), rows);
    const auto& focus = nav_.Focus();

    for (int t = 0; t < 2; ++t) {
        const auto& e = rows[t];
        const float w = (slots.W() - 12 * s) * .5f;
        const v2::Box b{ImVec2(slots.min.x + t * (w + 12 * s), slots.min.y), ImVec2(slots.min.x + t * (w + 12 * s) + w, slots.max.y)};
        const bool hovered = PressEntry(nav_, rows, e, b, action).hovered, focused = e.id == focus;
        v2::CardGround(d, b, focused, hovered, t == slot_);
        FighterTile(d, v2::Inset(b, 8 * s, 6 * s), pick_.team[t], roster, t ? "PARTNER" : "POINT");
        if (focused) v2::Focus(d, b.min, b.max);
    }
    v2::SectionHeading(d, body.min, std::string("Characters for ") + (slot_ ? "partner" : "point"));
    body.min.y += 24 * s;
    const float cellWidth = (body.W() - gap * (columns - 1)) / columns;
    for (int i = 0; i < count; ++i) {
        const auto& e = rows[2 + i];
        const ImVec2 at(body.min.x + (i % columns) * (cellWidth + gap), body.min.y + (i / columns) * (cellHeight + gap));
        const v2::Box b{at, ImVec2(at.x + cellWidth, at.y + cellHeight)};
        const bool hovered = PressEntry(nav_, rows, e, b, action).hovered, focused = e.id == focus;
        v2::CardGround(d, b, focused, hovered, e.valueHighlighted);
        v2::Text(d, ImVec2(b.min.x + 4 * s, b.min.y + 6 * s), b.W() - 8 * s, roster[i].code, 17 * s, c.text, HeadingFont(), true);
        v2::Text(d, ImVec2(b.min.x + 4 * s, b.min.y + 25 * s), b.W() - 8 * s, roster[i].name == roster[i].code ? "" : roster[i].name, 12 * s, c.muted, nullptr, true);
        if (focused) v2::Focus(d, b.min, b.max);
    }
    if (!narrow) {
        v2::Box panel = v2::Inset(v2::Panel(d, side, slot_ ? "Partner" : "Point", f.chara.empty() ? "No pick" : NameOf(roster, f.chara).c_str()), 8 * s, 8 * s);
        const v2::Box done = v2::CutBottom(panel, 48 * s, 8 * s);
        ValueRow(d, nav_, rows, Find(rows, "costume"), v2::CutTop(panel, 48 * s), action);
        ValueRow(d, nav_, rows, Find(rows, "colour"), v2::CutTop(panel, 48 * s, 10 * s), action);
        v2::SectionHeading(d, ImVec2(panel.min.x + 14 * s, panel.min.y), "Gems");
        panel.min.y += 22 * s;
        const float gemHeight = (std::min)(48 * s, panel.H() / GemSlots);
        for (int g = 0; g < GemSlots; ++g) ValueRow(d, nav_, rows, Find(rows, "gem-" + std::to_string(g)), v2::CutTop(panel, gemHeight), action);
        ButtonRow(d, nav_, rows, rows.back(), done, action, v2::ButtonKind::Primary);
    }
    Hints(bar, nav_, rows, action, "Cancel", "Saved when you press Done", c.muted);

    if (action.kind == MenuAction::Adjust) {
        // The guests have one costume.
        if (action.id == "costume") f.costume = OneCostume(f.chara) ? 0 : ((f.costume + action.delta) % Costumes + Costumes) % Costumes;
        if (action.id == "colour") f.colour = ((f.colour + action.delta) % Colours + Colours) % Colours;
        if (action.id.compare(0, 4, "gem-") == 0) {
            // ponytail: ids are not checked against the player's gems yet; None sits below 0.
            auto& gem = f.gems[action.id[4] - '0'];
            const int next = (gem == NoGem ? -1 : gem) + action.delta;
            gem = next < 0 ? NoGem : static_cast<std::uint16_t>((std::min)(next, 999));
        }
    }
    if (action.kind != MenuAction::Activate) return;
    if (action.id == "slot-0" || action.id == "slot-1") slot_ = action.id[5] - '0';
    else if (action.id.compare(0, 6, "chara-") == 0) {
        f.chara = roster[std::stoi(action.id.substr(6))].code;
        if (OneCostume(f.chara)) f.costume = 0;
        // Point picked: the partner is next.
        if (slot_ == 0) { slot_ = 1; nav_.Focus("slot-1", rows); }
    } else if (action.id == "done") {
        out.push_back({Action::Kind::SetPick, seat_, pick_});
        nav_.Return();
    }
}
} }
