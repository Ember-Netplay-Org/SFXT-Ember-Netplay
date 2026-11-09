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
// A column of rows, Up and Down walking it.
void LinkColumn(std::vector<MenuEntry>& rows) {
    for (std::size_t k = 0; k < rows.size(); ++k)
        Link(rows[k], {}, {}, k ? rows[k - 1].id : "", k + 1 < rows.size() ? rows[k + 1].id : "");
}
// A fighter's placeholder portrait: its role, code, name, costume and colour (no art yet).
void FighterTile(ImDrawList* d, v2::Box b, const room::Fighter& f, const std::vector<RosterEntry>& roster, const char* role) {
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
    v2::Text(d, {in.min.x, y}, in.W(), "Costume " + std::to_string(f.costume + 1) + Dot + "Colour " + std::to_string(f.colour + 1), 12 * s, c.muted, nullptr, true);
}
// The window, its header and the hint bar's box; returns the body.
v2::Box Frame(const char* title, const std::string& eyebrow, const std::vector<v2::HeaderChip>& chips, v2::Box& bar) {
    const float s = Scale();
    const auto win = ImGui::GetWindowPos(), size = ImGui::GetWindowSize();
    const bool narrow = v2::Narrow(size.x, s);
    v2::Box screen{win, ImVec2(win.x + size.x, win.y + size.y)};
    bar = v2::CutBottom(screen, (narrow ? 48 : 56) * s, 16 * s);
    const float side = v2::SideMargin(size.x, s);
    v2::Box content{ImVec2(screen.min.x + side, screen.min.y + v2::Pad(size.x, s)), ImVec2(screen.max.x - side, screen.max.y)};
    ImGui::SetCursorScreenPos(content.min);
    ImGui::BeginGroup();
    v2::Header(title, eyebrow.c_str(), chips);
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
// measured. The band is the model's (room::PingBandOf), so the colour and the tests agree on one set of limits.
LatencyMark Latency(PingBand ping, int rttMs) {
    LatencyMark mark;
    if (ping == PingBand::Measuring) { mark.text = "..."; mark.tip = "Measuring the ping"; }
    if (ping == PingBand::Good || ping == PingBand::Fair || ping == PingBand::Poor) {
        mark.text = mark.routed = std::to_string(rttMs) + " ms";
        mark.tip = "Round trip to this member, as the bridge measures it";
        mark.color = ImGui::ColorConvertFloat4ToU32(ToneColor(ping == PingBand::Good ? Tone::Success : ping == PingBand::Fair ? Tone::Pending : Tone::Error));
    }
    return mark;
}
// A member row (the members panels): name, where it is (the host says so), its ping, and a danger mark on one that
// cannot play here.
void MemberLine(ImDrawList* d, v2::Box r, const std::string& name, bool self, const std::string& where, bool host, bool alert, PingBand ping, int rttMs) {
    const float s = Scale();
    const auto& c = v2::Colors();
    v2::RowGround(d, r, false, false);
    MemberCardView card;
    card.name = name;
    card.label = name + (self ? " (you)" : "");
    card.status = host ? where + Dot + "Host" : where;
    card.latency = Latency(ping, rttMs);
    DrawMemberRow(card, r.min, r.max);
    if (alert) d->AddRectFilled(r.min, ImVec2(r.min.x + 3 * s, r.max.y), c.danger);
}
std::string Join(const std::vector<std::string>& names) {
    std::string out;
    for (const auto& n : names) out += (out.empty() ? "" : ", ") + n;
    return out;
}
// A value from a fixed list, `delta` steps along it, stopping at the ends.
template <class T, std::size_t N>
T StepIn(const T (&values)[N], T now, int delta) {
    const auto at = std::find(std::begin(values), std::end(values), now);
    const int i = at == std::end(values) ? 0 : static_cast<int>(at - std::begin(values));
    return values[(std::max)(0, (std::min)(static_cast<int>(N) - 1, i + delta))];
}
std::string DelayText(int delay) { return delay ? std::to_string(delay) + (delay > 1 ? " frames" : " frame") : "Auto"; }
std::string ModeText(room::Mode m) { return m == room::Mode::Pairs ? "2v2" : "1v1"; }
std::string RotationText(room::Rotation r) {
    return r == room::Rotation::WinnerStays ? "Winner stays" : r == room::Rotation::LoserStays ? "Loser stays" : "Both rotate";
}
std::string PolicyText(room::DelayPolicy p) {
    return p == room::DelayPolicy::Auto ? "Auto, from the ping" : p == room::DelayPolicy::Shared ? "Shared, the highest" : "Each their own";
}
std::string TimerText(int timer) { return timer ? std::to_string(timer) : "No limit"; }
std::string FirstToText(int n) { return "First to " + std::to_string(n); }

// The legacy forced room (Room.cxx) as a table: its line's first two at P1 and P2, the rest in line. Its rules are the
// game's own and the stage the host's; each player plays at its own delay. It does not honour the rules' rounds,
// timer or a random stage, and has no roles or start of its own (Draw below drops those asks), so it offers no role
// and no Start. START deletes it with the ui:: legacy types once the sidecar runs the room's model.
TableView LegacyTable(const RoomView& r) {
    TableView v;
    const bool joined = r.isHost || !r.ticket.empty();
    v.stage = !joined ? TableStage::Home : r.phase == Phase::Lobby ? TableStage::Lobby : TableStage::Playing;
    v.isHost = r.isHost;
    v.isPublic = r.isPublic;
    v.code = r.ticket;
    v.status = r.status;
    v.rooms = r.rooms;
    v.listing = r.listing;
    v.version = r.version;
    v.rules.rounds = r.rules.rounds;
    v.rules.timer = r.rules.timer;
    v.rules.delay = room::DelayPolicy::Own;
    const std::string stage = r.stage.substr(0, r.stage.find('/'));
    const auto& stages = room::Stages();
    if (std::find(stages.begin(), stages.end(), stage) != stages.end()) v.rules.stage = stage;
    v.delay = r.delay;
    v.seats[0].open = v.seats[1].open = true;
    std::vector<std::pair<int, std::string>> line;
    for (int i = 0; i < 4; ++i) {
        const Seat& seat = r.seats[i];
        if (!seat.occupied) continue;
        RoomMember m;
        m.id = i; m.name = seat.name; m.self = seat.local; m.host = i == 0;
        m.where = seat.mismatch.empty() ? seat.connection : seat.mismatch;
        m.alert = !seat.mismatch.empty();
        v.members.push_back(m);
        const room::Pick pick{{seat.pick.team[0].chara, seat.pick.team[0].costume, seat.pick.team[0].colour},
                              {seat.pick.team[1].chara, seat.pick.team[1].costume, seat.pick.team[1].colour}};
        if (seat.place == 0 || seat.place == 1) {
            TableSeat& t = v.seats[seat.place];
            t.member = i; t.name = seat.name; t.self = seat.local; t.ready = seat.ready; t.pick = pick;
        } else if (seat.place > 1) line.push_back({seat.place, seat.name});
        if (!seat.local) continue;
        v.seat = seat.place == 0 || seat.place == 1 ? seat.place : -1;
        v.ready = seat.ready;
        v.pick = pick;
        v.canPick = v.canReady = v.stage == TableStage::Lobby;
    }
    std::sort(line.begin(), line.end());
    for (const auto& [place, name] : line) v.line.push_back(name);
    return v;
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

void UseLook() {
    // Ember's palette with red for its orange: the accent, its light, and the grounds it tints (hue turned, lightness kept).
    auto red = v2::Colors();
    red.button = IM_COL32(56, 37, 36, 255); red.header = IM_COL32(58, 32, 31, 255); red.hover = IM_COL32(89, 45, 43, 255);
    red.border = IM_COL32(68, 50, 49, 255); red.accent = IM_COL32(255, 85, 85, 255); red.accentLight = IM_COL32(255, 120, 104, 255);
    v2::SetPalette(red);
}

void RoomScreen::OpenPicker(const room::Pick& pick) {
    slot_ = 0; pick_ = pick;
    nav_.Push("team");
}

std::vector<TableAction> RoomScreen::Draw(const TableView& view, const std::vector<RosterEntry>& roster) {
    std::vector<TableAction> out;
    BeginScreen("SFxT room");
    const bool inRoom = view.stage == TableStage::Lobby || view.stage == TableStage::Playing;
    // A screen whose reason is gone closes: the picker without picks to change, the rules off the host or the lobby,
    // the list once in a room.
    const auto& screen = nav_.Screen();
    if ((screen == "team" && !view.canPick) || (screen == "rules" && (!view.isHost || view.stage != TableStage::Lobby)) ||
        (screen == "browse" && inRoom))
        nav_.Return();
    if (nav_.Screen() == "team") DrawPicker(view, roster, out);
    else if (nav_.Screen() == "rules") DrawRules(view, out);
    else if (nav_.Screen() == "browse") DrawBrowse(nav_, view.rooms, view.listing, view.version, out);
    else if (inRoom) DrawTable(view, roster, out);
    else DrawHome(view, out);
    stage_ = view.stage;
    ImGui::End();
    return out;
}

std::vector<Action> RoomScreen::Draw(const RoomView& legacy, const std::vector<RosterEntry>& roster) {
    std::vector<Action> out;
    int local = -1;
    for (int i = 0; i < 4; ++i) if (legacy.seats[i].occupied && legacy.seats[i].local) local = i;
    for (const TableAction& a : Draw(LegacyTable(legacy), roster)) {
        using K = TableAction::Kind;
        switch (a.kind) {
        case K::Host: out.push_back({Action::Kind::CopyTicket}); break;
        case K::Join: out.push_back({Action::Kind::PasteTicket, -1, {}, {}, false, a.text}); break;
        case K::Browse: out.push_back({Action::Kind::Browse}); break;
        case K::Close: out.push_back({Action::Kind::Close}); break;
        case K::Leave: out.push_back({Action::Kind::Stand, local}); break;
        case K::SetPublic: { Action p{Action::Kind::SetPublic}; p.ready = a.on; out.push_back(p); break; }
        case K::SetPick: {
            Action p{Action::Kind::SetPick, local};
            p.pick.team[0].chara = a.pick.point.chara; p.pick.team[0].costume = a.pick.point.costume; p.pick.team[0].colour = a.pick.point.colour;
            p.pick.team[1].chara = a.pick.partner.chara; p.pick.team[1].costume = a.pick.partner.costume; p.pick.team[1].colour = a.pick.partner.colour;
            out.push_back(p);
            break;
        }
        case K::Ready:
            if (local >= 0 && a.on != legacy.seats[local].ready) { Action r{Action::Kind::Ready, local}; r.ready = a.on; out.push_back(r); }
            if (a.delay != legacy.delay) { Action r{Action::Kind::SetDelay}; r.delay = a.delay; out.push_back(r); }
            break;
        case K::SetRules:
            // The legacy room plays the game's rounds and timer; only the stage travels.
            if (!a.rules.stage.empty()) out.push_back({Action::Kind::SetStage, -1, {}, {}, false, a.rules.stage});
            break;
        case K::SetRole: case K::Start: break; // its line takes everyone, and a match starts when its two are ready
        }
    }
    return out;
}

void RoomScreen::DrawHome(const TableView& view, std::vector<TableAction>& out) {
    const float s = Scale();
    const auto& c = v2::Colors();
    auto* d = ImGui::GetWindowDrawList();
    const bool joining = view.stage == TableStage::Joining;
    std::vector<v2::HeaderChip> chips;
    if (joining) chips.push_back({"Connecting", c.live});
    v2::Box bar;
    v2::Box body = Frame("Online", "SFxT" + std::string(Dot) + "Ember room", chips, bar);
    std::vector<MenuEntry> rows;
    if (joining) rows.push_back(Row("leave", "Cancel", {}));
    else {
        rows.push_back(Row("host", "Host a room", {}, view.canOpen));
        rows.push_back(Row("join", "Join by code", {}, view.canOpen));
        rows.back().hint = "Paste and join";
        rows.push_back(Row("browse", "Public rooms", {}));
    }
    LinkColumn(rows);
    if (view.stage != stage_) nav_.Focus(rows.front().id, rows);
    MenuAction action = nav_.Update(ReadMenuInput(), rows);
    if (action.kind == MenuAction::Close || action.kind == MenuAction::Back) out.push_back({TableAction::Kind::Close});

    const bool narrow = v2::Narrow(ImGui::GetWindowWidth(), s);
    v2::Box column = body;
    const v2::Box side = narrow ? v2::Box{} : v2::CutRight(column, (std::max)(360 * s, body.W() * .5f), 24 * s);
    v2::Box in = v2::CutLeft(column, (std::min)(column.W(), 420 * s));
    for (const auto& row : rows)
        ButtonRow(d, nav_, rows, row, v2::CutTop(in, 52 * s, 10 * s), action, row.id == "host" ? v2::ButtonKind::Primary : v2::ButtonKind::Secondary);
    // Wrapped: an expiry reason or the bridge's error can run past the column.
    d->AddText(ImGui::GetFont(), 15 * s, in.min, view.alert ? c.danger : c.muted, view.status.c_str(), nullptr, in.W());
    if (!narrow) {
        v2::Box how = v2::Inset(v2::Panel(d, side, "How it works"), 12 * s, 10 * s);
        for (const char* line : {"1. Host a room, or join one by its code or from the public list.",
                                 "2. Sit at the table, pick your team, Ready. The line plays next; winner stays.",
                                 "3. The host starts: every machine goes straight into the battle, with rollback."}) {
            v2::Text(d, how.min, how.W(), line, 15 * s, c.text);
            v2::CutTop(how, 40 * s, 4 * s);
        }
    }
    Hints(bar, nav_, rows, action, "Back", joining ? view.status : "", joining ? c.live : c.muted);

    if (action.kind != MenuAction::Activate) return;
    if (action.id == "host") out.push_back({TableAction::Kind::Host});
    else if (action.id == "join") { const char* text = ImGui::GetClipboardText(); out.push_back({TableAction::Kind::Join, text ? text : ""}); }
    else if (action.id == "browse") { out.push_back({TableAction::Kind::Browse}); nav_.Push("browse"); }
    else if (action.id == "leave") out.push_back({TableAction::Kind::Leave});
}

void RoomScreen::DrawTable(const TableView& view, const std::vector<RosterEntry>& roster, std::vector<TableAction>& out) {
    const float s = Scale();
    const auto& c = v2::Colors();
    auto* d = ImGui::GetWindowDrawList();
    const bool narrow = v2::Narrow(ImGui::GetWindowWidth(), s);
    const bool playing = view.stage == TableStage::Playing, pairs = view.rules.mode == room::Mode::Pairs;

    std::vector<v2::HeaderChip> chips;
    if (view.isHost) chips.push_back({"Host", c.accent});
    chips.push_back({ModeText(view.rules.mode), c.muted});
    if (playing) chips.push_back({"Playing", c.live});
    v2::Box bar;
    const std::string eyebrow = "SFxT" + std::string(Dot) + "Online" + Dot + (view.isPublic ? "Public room" : "Private room");
    v2::Box body = Frame("Room", eyebrow, chips, bar);

    // The buttons, a line of them across the table's foot; Your delay on the right column. A host whose code could not
    // be stored shares its long ticket instead.
    const bool shortCode = view.code.size() <= kShortCodeMax;
    std::vector<MenuEntry> rows;
    rows.push_back(Row("ready", view.ready ? "Not ready" : "Ready", {}, view.canReady));
    rows.push_back(Row("team", "Team", {}, view.canPick));
    rows.push_back(Row("role", view.role == room::Role::Play ? "Watch only" : "Join the line", {}, view.canRole));
    if (view.isHost) {
        rows.push_back(Row("start", "Start match", {}, view.canStart));
        rows.push_back(Row("rules", "Rules", {}, !playing));
    }
    rows.push_back(Row("copy", shortCode ? "Copy code" : "Copy ticket", {}, !view.code.empty()));
    rows.push_back(Row("leave", "Leave room", {}));
    const int count = static_cast<int>(rows.size());
    v2::Box tables = body;
    const v2::Box column = narrow ? v2::Box{} : v2::CutRight(tables, (std::max)(320 * s, body.W() * .3f), 24 * s);
    const int across = (std::max)(2, (std::min)(count, static_cast<int>(tables.W() / (150 * s))));
    const int lines = (count + across - 1) / across;
    for (int k = 0; k < count; ++k) {
        const int col = k % across, line = k / across;
        const auto id = [&](int i) { return i >= 0 && i < count ? rows[i].id : std::string(); };
        Link(rows[k], col ? id(k - 1) : "", col + 1 < across && k + 1 < count ? id(k + 1) : (narrow ? "" : "delay"),
            line ? id(k - across) : "", line + 1 < lines ? id((std::min)(k + across, count - 1)) : "");
    }
    // Each player's own, as in Ember: it delays only their inputs (or all, as the host's rules say).
    rows.push_back(Value("delay", "Your delay", DelayText(view.delay), {}, view.canPick));
    Link(rows.back(), {}, {}, rows[across - 1].id, rows[across - 1].id);
    if (view.stage != stage_) nav_.Focus(view.canReady ? "ready" : view.canPick ? "team" : "copy", rows);
    MenuAction action = nav_.Update(ReadMenuInput(), rows);
    // Back on the room itself hides it; the room stays joined.
    if (action.kind == MenuAction::Close || action.kind == MenuAction::Back) out.push_back({TableAction::Kind::Close});

    // The table's heading, with the set beside it.
    const float headingWidth = v2::SectionHeading(d, tables.min, "Table", c.muted);
    const std::string set = FirstToText(view.rules.firstTo) + Dot + RotationText(view.rules.rotation) +
        (view.rules.firstTo > 1 ? Dot + std::string("Set ") + std::to_string(view.score[0]) + "-" + std::to_string(view.score[1]) : "");
    const float setWidth = ImGui::GetFont()->CalcTextSizeA(15 * s, FLT_MAX, 0, set.c_str()).x;
    d->AddText(ImGui::GetFont(), 15 * s, ImVec2(tables.max.x - setWidth, tables.min.y), c.muted, set.c_str());
    d->AddLine(ImVec2(tables.min.x + headingWidth + 12 * s, tables.min.y + 9 * s), ImVec2(tables.max.x - setWidth - 12 * s, tables.min.y + 9 * s), c.border, s);
    v2::CutTop(tables, 20 * s, 12 * s);

    // The buttons along the bottom.
    const v2::Box buttonBox = v2::CutBottom(tables, (lines * 60 - 12) * s, 12 * s);
    const float bw = (buttonBox.W() - (across - 1) * 12 * s) / across;
    for (int k = 0; k < count; ++k) {
        const ImVec2 at(buttonBox.min.x + (k % across) * (bw + 12 * s), buttonBox.min.y + (k / across) * 60 * s);
        const bool primary = rows[k].id == (view.canStart ? "start" : "ready");
        const auto kind = rows[k].id == "leave" ? v2::ButtonKind::Danger : primary ? v2::ButtonKind::Primary : v2::ButtonKind::Secondary;
        ButtonRow(d, nav_, rows, rows[k], {at, ImVec2(at.x + bw, at.y + 48 * s)}, action, kind);
    }
    // Over the buttons: the code, the line and those who watch, and the last result.
    const v2::Box codeLine = v2::CutBottom(tables, 18 * s, 8 * s);
    v2::Text(d, codeLine.min, codeLine.W(), view.code.empty() ? "No code yet" : (shortCode ? "Room code  " : "Ticket  ") + view.code, 14 * s, view.code.empty() ? c.muted : c.text);
    const v2::Box watchLine = v2::CutBottom(tables, 18 * s, 4 * s);
    v2::Text(d, watchLine.min, watchLine.W(), "Watching  " + (view.watching.empty() ? std::string("nobody") : Join(view.watching)), 14 * s, c.muted);
    const v2::Box lineLine = v2::CutBottom(tables, 18 * s, 4 * s);
    v2::Text(d, lineLine.min, lineLine.W(), "Line  " + (view.line.empty() ? std::string("nobody waiting") : Join(view.line)), 14 * s, view.line.empty() ? c.muted : c.text);
    if (!view.result.empty()) {
        const v2::Box resultLine = v2::CutBottom(tables, 18 * s, 4 * s);
        v2::Text(d, resultLine.min, resultLine.W(), view.result, 14 * s, c.accentLight, HeadingFont());
    }

    // Two table lines: P1 faces P2, and P3 faces P4 under them (2v2's second fighters, side 1 against side 2).
    const float lineGap = 8 * s, mid = 96 * s, line = (std::min)(124 * s, (tables.H() - lineGap) / 2);
    for (int pair = 0; pair < 2; ++pair) {
        const v2::Box b{ImVec2(tables.min.x, tables.min.y + pair * (line + lineGap)), ImVec2(tables.max.x, tables.min.y + pair * (line + lineGap) + line)};
        const float half = (b.W() - mid) * .5f;
        for (int side = 0; side < 2; ++side) {
            const int i = pair * 2 + side;
            const TableSeat& seat = view.seats[i];
            const v2::Box h{ImVec2(b.min.x + side * (half + mid), b.min.y), ImVec2(b.min.x + side * (half + mid) + half, b.max.y)};
            const bool taken = seat.member != room::kNoMember;
            if (taken && seat.ready && !playing) v2::Glow(d, h.min, h.max, c.ready, .35f, 12 * s, 4 * s);
            v2::CardGround(d, h, false, false, seat.self);
            const v2::Box in = v2::Inset(h, 12 * s, 10 * s);
            const std::string label = "P" + std::to_string(i + 1);
            if (!taken) {
                v2::Text(d, in.min, in.W(), label, 13 * s, c.muted, HeadingFont());
                v2::Text(d, ImVec2(in.min.x, in.min.y + 20 * s), in.W(), seat.open ? "Open seat" : "2v2 seat", 18 * s, c.muted, HeadingFont());
                v2::Text(d, ImVec2(in.min.x, in.max.y - 15 * s), in.W(), seat.open ? "The line's next sits here" : "Opens when the host plays 2v2", 13 * s, c.muted);
                continue;
            }
            d->AddRect(h.min, h.max, c.accent, 4 * s, 0, s);
            const std::string chip = playing ? "Playing" : seat.ready ? "Ready" : "Not ready";
            const float chipWidth = v2::ChipWidth(chip);
            v2::Chip(d, ImVec2(in.max.x - chipWidth, in.min.y - 2 * s), chip, playing ? c.live : seat.ready ? c.ready : c.muted);
            NoteUserText(seat.name);
            v2::TagView tag;
            tag.name = seat.name + (seat.self ? " (you)" : "");
            tag.status = label + (seat.ping == PingBand::None ? "" : Dot + Latency(seat.ping, seat.rttMs).text);
            v2::Tag(d, in.min, in.W() - chipWidth - 8 * s, tag, v2::TagSize::S);
            // 2v2: each plays one fighter, its point.
            const auto& p = seat.pick;
            const std::string picks = pairs ? NameOf(roster, p.point.chara) : NameOf(roster, p.point.chara) + " / " + NameOf(roster, p.partner.chara);
            v2::Text(d, ImVec2(in.min.x, in.max.y - 38 * s), in.W(), picks, 16 * s, c.text, HeadingFont());
            v2::Text(d, ImVec2(in.min.x, in.max.y - 15 * s), in.W(), seat.note, 13 * s, c.muted);
        }
        const float x = b.min.x + half;
        v2::Text(d, ImVec2(x, b.min.y + 10 * s), mid, pair ? "2V2" : "TABLE", 12 * s, c.muted, HeadingFont(), true);
        if (view.seats[pair * 2].open) v2::Chip(d, ImVec2(x + (mid - v2::ChipWidth("VS")) * .5f, b.min.y + line * .5f - 4 * s), "VS", c.accent);
    }

    if (!narrow) {
        // Members over the rules, each a panel, as the room's members over its chat.
        v2::Box membersBox = column;
        // The rules panel: its head, two lines and Your delay; the members get the rest, six rows of 48 at 720 lines.
        const v2::Box rulesBox = v2::CutBottom(membersBox, (std::min)(column.H() * .4f, (56 + 2 * 24 + 54 + 12) * s), 16 * s);
        const std::string count = std::to_string(view.members.size()) + "/" + std::to_string(kMaxMembers);
        v2::Box list = v2::Inset(v2::Panel(d, membersBox, "Members", count.c_str()), 8 * s, 8 * s);
        for (const auto& m : view.members) {
            if (list.H() < 48 * s) break;
            NoteUserText(m.name);
            MemberLine(d, v2::CutTop(list, 48 * s, 2 * s), m.name, m.self, m.where, m.host, m.alert, m.ping, m.rttMs);
        }
        v2::Box rules = v2::Inset(v2::Panel(d, rulesBox, "Rules", view.isHost ? "You set these" : "The host sets these"), 12 * s, 8 * s);
        const v2::Box delayRow = v2::CutBottom(rules, 48 * s, 6 * s);
        const std::string facts[] = {
            ModeText(view.rules.mode) + Dot + std::to_string(view.rules.rounds) + (view.rules.rounds > 1 ? " rounds" : " round") + Dot + "Timer " +
                TimerText(view.rules.timer) + Dot + (view.rules.stage.empty() ? std::string("Random stage") : view.rules.stage),
            "Delay " + PolicyText(view.rules.delay)};
        for (const auto& fact : facts) {
            v2::Text(d, rules.min, rules.W(), fact, 15 * s, c.text);
            v2::CutTop(rules, 22 * s, 2 * s);
        }
        ValueRow(d, nav_, rows, rows.back(), delayRow, action);
    }
    Hints(bar, nav_, rows, action, "Back", view.status, view.alert ? c.danger : playing ? c.live : c.muted);

    if (action.kind == MenuAction::Adjust && action.id == "delay") {
        constexpr int delays[] = {0, 1, 2, 3, 4, 5, 6, 7, 8};
        TableAction a{TableAction::Kind::Ready};
        a.on = view.ready; a.delay = StepIn(delays, view.delay, action.delta);
        if (a.delay != view.delay) out.push_back(a);
    }
    if (action.kind != MenuAction::Activate) return;
    if (action.id == "ready") { TableAction a{TableAction::Kind::Ready}; a.on = !view.ready; a.delay = view.delay; out.push_back(a); }
    else if (action.id == "team") OpenPicker(view.pick);
    else if (action.id == "role") { TableAction a{TableAction::Kind::SetRole}; a.role = view.role == room::Role::Play ? room::Role::Watch : room::Role::Play; out.push_back(a); }
    else if (action.id == "start") out.push_back({TableAction::Kind::Start});
    else if (action.id == "rules") OpenRules();
    else if (action.id == "copy") ImGui::SetClipboardText(view.code.c_str());
    else if (action.id == "leave") out.push_back({TableAction::Kind::Leave});
}

void RoomScreen::DrawRules(const TableView& view, std::vector<TableAction>& out) {
    const float s = Scale();
    auto* d = ImGui::GetWindowDrawList();
    v2::Box bar;
    v2::Box body = Frame("Rules", "Room" + std::string(Dot) + "Host", {}, bar);
    const room::Rules& r = view.rules;
    std::vector<MenuEntry> rows = {
        Value("mode", "Mode", ModeText(r.mode) + (r.mode == room::Mode::Pairs ? ", four players" : ""), {}),
        Value("rounds", "Rounds", std::to_string(r.rounds), {}),
        Value("timer", "Timer", TimerText(r.timer), {}),
        Value("stage", "Stage", r.stage.empty() ? "Random" : r.stage, {}),
        Value("delay", "Input delay", PolicyText(r.delay), {}),
        Value("rotation", "After a set", RotationText(r.rotation), {}),
        Value("firstto", "Set", FirstToText(r.firstTo), {}),
        Value("public", "Public", sf4e::loc::T(view.isPublic ? "common.on" : "common.off"), {}),
        Row("done", "Done", {}),
    };
    LinkColumn(rows);
    MenuAction action = nav_.Update(ReadMenuInput(), rows);
    v2::Box column = v2::CutLeft(body, (std::min)(body.W(), 620 * s));
    for (const auto& row : rows) {
        const v2::Box b = v2::CutTop(column, 48 * s, 6 * s);
        if (row.adjustable) ValueRow(d, nav_, rows, row, b, action);
        else ButtonRow(d, nav_, rows, row, b, action, v2::ButtonKind::Primary);
    }
    Hints(bar, nav_, rows, action, "Back", "A change takes everyone's Ready down", v2::Colors().muted);

    if (action.kind == MenuAction::Activate && action.id == "done") nav_.Return();
    if (action.kind != MenuAction::Adjust) return;
    if (action.id == "public") { TableAction a{TableAction::Kind::SetPublic}; a.on = !view.isPublic; out.push_back(a); return; }
    room::Rules next = r;
    const int delta = action.delta;
    if (action.id == "mode") next.mode = delta > 0 ? room::Mode::Pairs : room::Mode::Singles;
    if (action.id == "rounds") next.rounds = StepIn(room::kRoundCounts, r.rounds, delta);
    if (action.id == "timer") next.timer = StepIn(room::kTimers, r.timer, delta);
    if (action.id == "stage") {
        // Random, then every stage, wrapping.
        std::vector<std::string> stages = {""};
        for (const auto& code : room::Stages()) stages.push_back(code);
        const auto at = std::find(stages.begin(), stages.end(), r.stage);
        const int n = static_cast<int>(stages.size()), i = at == stages.end() ? 0 : static_cast<int>(at - stages.begin());
        next.stage = stages[((i + delta) % n + n) % n];
    }
    if (action.id == "delay") next.delay = static_cast<room::DelayPolicy>((std::max)(0, (std::min)(2, static_cast<int>(r.delay) + delta)));
    if (action.id == "rotation") next.rotation = static_cast<room::Rotation>((std::max)(0, (std::min)(2, static_cast<int>(r.rotation) + delta)));
    if (action.id == "firstto") next.firstTo = (std::max)(1, (std::min)(room::kMaxFirstTo, r.firstTo + delta));
    if (next != r) { TableAction a{TableAction::Kind::SetRules}; a.rules = next; out.push_back(a); }
}

void RoomScreen::DrawBrowse(MenuNavigation& nav, const std::vector<ListedRoom>& rooms, bool listing, const std::string& version, std::vector<TableAction>& out) {
    const float s = Scale();
    const auto& c = v2::Colors();
    auto* d = ImGui::GetWindowDrawList();
    v2::Box bar;
    v2::Box body = Frame("Public rooms", "Room" + std::string(Dot) + "Browse", {}, bar);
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
    if (action.id == "refresh") out.push_back({TableAction::Kind::Browse});
    else if (action.id.compare(0, 5, "room-") == 0) {
        out.push_back({TableAction::Kind::Join, rooms[std::stoi(action.id.substr(5))].code});
        nav.Return();
    }
}

std::vector<NativeAction> RoomScreen::DrawNative(const NativeRoomView& view) {
    std::vector<NativeAction> out;
    BeginScreen("SFxT online");
    if (online_.Screen() == "browse") {
        std::vector<TableAction> picked;
        DrawBrowse(online_, view.rooms, view.listing, view.version, picked);
        // The list's own words: Refresh lists again, a room joins by its code. DrawBrowse asks nothing else.
        for (const auto& a : picked) {
            if (a.kind == TableAction::Kind::Browse) out.push_back({NativeAction::Kind::Browse});
            else if (a.kind == TableAction::Kind::Join) out.push_back({NativeAction::Kind::Join, a.text});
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
                MemberLine(d, r, m.name, m.self, "Seat " + std::to_string(m.seat + 1) + (m.up ? "" : Dot + std::string("left")), m.host, false, m.ping, m.rttMs);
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

void RoomScreen::DrawPicker(const TableView& view, const std::vector<RosterEntry>& roster, std::vector<TableAction>& out) {
    const float s = Scale();
    const auto& c = v2::Colors();
    auto* d = ImGui::GetWindowDrawList();
    const bool pairs = view.rules.mode == room::Mode::Pairs;
    // 2v2: one fighter, the point.
    if (pairs) slot_ = 0;
    v2::Box bar;
    const std::string eyebrow = "Room" + std::string(Dot) + (view.seat >= 0 ? "P" + std::to_string(view.seat + 1) : std::string("In line"));
    v2::Box body = Frame(pairs ? "Fighter" : "Team", eyebrow, {}, bar);
    const bool narrow = v2::Narrow(ImGui::GetWindowWidth(), s);
    // The roster grid at the left, the slot's costume and colour at the right.
    v2::Box side = narrow ? v2::Box{} : v2::CutRight(body, (std::min)(400 * s, body.W() * .36f), 24 * s);
    const v2::Box slots = v2::CutTop(body, 124 * s, 14 * s);
    const float gap = 6 * s, cellHeight = 44 * s;
    const int columns = (std::max)(4, static_cast<int>((body.W() + gap) / (84 * s + gap)));
    const int count = static_cast<int>(roster.size()), slotCount = pairs ? 1 : 2;
    room::Fighter& f = slot_ ? pick_.partner : pick_.point;
    const room::Fighter& other = slot_ ? pick_.point : pick_.partner;

    std::vector<MenuEntry> rows;
    const auto chara = [](int i) { return "chara-" + std::to_string(i); };
    for (int t = 0; t < slotCount; ++t) {
        auto e = Row("slot-" + std::to_string(t), pairs ? "Fighter" : t ? "Partner" : "Point", {});
        e.hint = "Choose for " + e.label;
        Link(e, t ? "slot-0" : "", t || pairs ? (narrow ? "" : "costume") : "slot-1", {}, count ? chara(t ? (std::min)(count - 1, columns / 2) : 0) : "");
        rows.push_back(std::move(e));
    }
    for (int i = 0; i < count; ++i) {
        // A team never has one fighter twice (1v1); in 2v2 taking the partner's swaps the two.
        auto e = Row(chara(i), roster[i].name, {}, pairs || roster[i].code != other.chara);
        e.hint = "Pick";
        e.valueHighlighted = roster[i].code == f.chara;
        Link(e, i % columns ? chara(i - 1) : "", i % columns < columns - 1 && i + 1 < count ? chara(i + 1) : "costume",
            i >= columns ? chara(i - columns) : (pairs || i % columns < columns / 2 ? "slot-0" : "slot-1"), i + columns < count ? chara(i + columns) : "");
        rows.push_back(std::move(e));
    }
    rows.push_back(Value("costume", "Costume", std::to_string(f.costume + 1), {}));
    Link(rows.back(), {}, {}, pairs ? "slot-0" : "slot-1", "colour");
    rows.push_back(Value("colour", "Colour", std::to_string(f.colour + 1), {}));
    Link(rows.back(), {}, {}, "costume", "done");
    rows.push_back(Row("done", "Done", {}));
    rows.back().hint = "Save";
    Link(rows.back(), count ? chara((std::min)(count - 1, columns - 1)) : "", {}, "colour", {});

    MenuAction action = nav_.Update(ReadMenuInput(), rows);
    const auto& focus = nav_.Focus();

    for (int t = 0; t < slotCount; ++t) {
        const auto& e = rows[t];
        const float w = pairs ? slots.W() * .5f : (slots.W() - 12 * s) * .5f;
        const v2::Box b{ImVec2(slots.min.x + t * (w + 12 * s), slots.min.y), ImVec2(slots.min.x + t * (w + 12 * s) + w, slots.max.y)};
        const bool hovered = PressEntry(nav_, rows, e, b, action).hovered, focused = e.id == focus;
        v2::CardGround(d, b, focused, hovered, t == slot_);
        FighterTile(d, v2::Inset(b, 8 * s, 6 * s), t ? pick_.partner : pick_.point, roster, pairs ? "FIGHTER" : t ? "PARTNER" : "POINT");
        if (focused) v2::Focus(d, b.min, b.max);
    }
    v2::SectionHeading(d, body.min, pairs ? std::string("Characters") : std::string("Characters for ") + (slot_ ? "partner" : "point"));
    body.min.y += 24 * s;
    const float cellWidth = (body.W() - gap * (columns - 1)) / columns;
    for (int i = 0; i < count; ++i) {
        const auto& e = rows[slotCount + i];
        const ImVec2 at(body.min.x + (i % columns) * (cellWidth + gap), body.min.y + (i / columns) * (cellHeight + gap));
        const v2::Box b{at, ImVec2(at.x + cellWidth, at.y + cellHeight)};
        const bool hovered = PressEntry(nav_, rows, e, b, action).hovered, focused = e.id == focus;
        v2::CardGround(d, b, focused, hovered, e.valueHighlighted);
        const ImU32 tone = e.enabled ? c.text : c.muted;
        v2::Text(d, ImVec2(b.min.x + 4 * s, b.min.y + 6 * s), b.W() - 8 * s, roster[i].code, 17 * s, tone, HeadingFont(), true);
        v2::Text(d, ImVec2(b.min.x + 4 * s, b.min.y + 25 * s), b.W() - 8 * s, roster[i].name == roster[i].code ? "" : roster[i].name, 12 * s, c.muted, nullptr, true);
        if (focused) v2::Focus(d, b.min, b.max);
    }
    if (!narrow) {
        v2::Box panel = v2::Inset(v2::Panel(d, side, pairs ? "Fighter" : slot_ ? "Partner" : "Point", NameOf(roster, f.chara).c_str()), 8 * s, 8 * s);
        const v2::Box done = v2::CutBottom(panel, 48 * s, 8 * s);
        ValueRow(d, nav_, rows, Find(rows, "costume"), v2::CutTop(panel, 48 * s), action);
        ValueRow(d, nav_, rows, Find(rows, "colour"), v2::CutTop(panel, 48 * s, 10 * s), action);
        ButtonRow(d, nav_, rows, rows.back(), done, action, v2::ButtonKind::Primary);
    }
    Hints(bar, nav_, rows, action, "Cancel", "Saved when you press Done; a new team takes your Ready down", c.muted);

    if (action.kind == MenuAction::Adjust) {
        if (action.id == "costume") f.costume = ((f.costume + action.delta) % room::kCostumes + room::kCostumes) % room::kCostumes;
        if (action.id == "colour") f.colour = ((f.colour + action.delta) % room::kColours + room::kColours) % room::kColours;
    }
    if (action.kind != MenuAction::Activate) return;
    if (action.id == "slot-0" || action.id == "slot-1") slot_ = action.id[5] - '0';
    else if (action.id.compare(0, 6, "chara-") == 0) {
        const std::string code = roster[std::stoi(action.id.substr(6))].code;
        if (code == other.chara) pick_.partner = pick_.point; // 2v2 only: the partner never matches the point
        f.chara = code;
        // Point picked: the partner is next; the team complete, Done is.
        if (!pairs && slot_ == 0) { slot_ = 1; nav_.Focus("slot-1", rows); }
        else nav_.Focus("done", rows);
    } else if (action.id == "done") {
        TableAction a{TableAction::Kind::SetPick};
        a.pick = pick_;
        out.push_back(a);
        nav_.Return();
    }
}
} }
