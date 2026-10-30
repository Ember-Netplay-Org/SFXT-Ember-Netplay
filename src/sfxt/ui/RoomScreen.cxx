#include "RoomScreen.hxx"
#include <common/Localization.hxx>
#include <ui/GameMenu.hxx>
#include <ui/MenuRows.hxx>
#include <ui/Theme.hxx>
#include <ui/V2.hxx>
#include <imgui.h>
#include <algorithm>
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
    if (focused != rows.end() && focused->enabled && !(focused->adjustable && MenuValueIsNumber(*focused))) {
        hints.push_back({MenuSelectGlyph(), focused->hint.empty() ? "Select" : focused->hint}); does.push_back(1);
    }
    if (back) { hints.push_back({MenuBackGlyph(), back}); does.push_back(2); }
    if (focused != rows.end() && focused->enabled && focused->adjustable) { hints.push_back({KeyboardPrompts() ? "keys-horizontal" : "horizontal", "Change"}); does.push_back(0); }
    const int hit = v2::HintBar(bar, hints, status, tone);
    if (hit >= 0 && hit < static_cast<int>(does.size())) {
        if (does[hit] == 1) action = nav.Choose(rows);
        else if (does[hit] == 2) action = nav.Return();
    }
}
// A value row on a panel: its ground, words and focus marks.
void ValueRow(ImDrawList* d, MenuNavigation& nav, const std::vector<MenuEntry>& rows, const MenuEntry& e, v2::Box b, MenuAction& action) {
    const float s = Scale(), valueWidth = 170 * s;
    const bool hovered = PressEntry(nav, rows, e, b, action, false, valueWidth).hovered, focused = e.id == nav.Focus();
    v2::RowGround(d, b, focused, hovered);
    DrawMenuRow(d, e, b, e.enabled, valueWidth, 14 * s);
    if (focused) v2::Focus(d, b.min, b.max);
}
void ButtonRow(ImDrawList* d, MenuNavigation& nav, const std::vector<MenuEntry>& rows, const MenuEntry& e, v2::Box b, MenuAction& action, v2::ButtonKind kind) {
    const bool hovered = PressEntry(nav, rows, e, b, action).hovered;
    v2::Button(d, b, e.label, kind, e.id == nav.Focus(), hovered, e.enabled);
}
const MenuEntry& Find(const std::vector<MenuEntry>& rows, const std::string& id) {
    return *std::find_if(rows.begin(), rows.end(), [&](const MenuEntry& e) { return e.id == id; });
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

void RoomScreen::OpenPicker(int seat, const Pick& pick) {
    seat_ = seat; slot_ = 0; pick_ = pick;
    nav_.Push("team");
}

std::vector<Action> RoomScreen::Draw(const RoomView& view, const std::vector<RosterEntry>& roster, const std::vector<std::string>& stages) {
    std::vector<Action> out;
    const auto* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->Pos);
    ImGui::SetNextWindowSize(vp->Size);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, v2::BoardGround(false));
    // The side margins as padding, so the header's chips end where the content does.
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(v2::SideMargin(vp->Size.x, Scale()), 0));
    ImGui::Begin("SFxT room", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNav);
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    // The picker closes when its seat is no longer this player's (stood up, room gone).
    if (nav_.Screen() == "team" && (seat_ < 0 || !view.seats[seat_].local || view.phase != Phase::Lobby)) nav_.Return();
    nav_.selectSteps = true;
    if (nav_.Screen() == "team") DrawPicker(view, roster, out);
    else if (nav_.Screen() == "browse") DrawBrowse(view, out);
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
    int seated = 0;
    bool allReady = true;
    for (const auto& seat : view.seats) if (seat.occupied) { ++seated; allReady &= seat.ready && seat.mismatch.empty(); }
    const bool canStart = view.isHost && lobby && seated >= 2 && allReady;

    std::vector<v2::HeaderChip> chips;
    if (view.isHost) chips.push_back({"Host", c.accent});
    if (view.phase == Phase::Starting) chips.push_back({"Starting", c.ready});
    if (view.phase == Phase::InMatch) chips.push_back({"In match", c.live});
    v2::Box bar;
    v2::Box body = Frame("Room", "SFxT \xC2\xB7 Versus", chips, bar);
    const bool narrow = v2::Narrow(ImGui::GetWindowWidth(), s);
    const int across = narrow ? 2 : 4;

    // The rows: the seats, the rules, this player's buttons and the ticket.
    std::vector<std::string> buttons;
    if (mine >= 0) buttons = {"ready", "team", "stand"};
    // Before a room: host one (Ready and the rest come with a seat), browse the public ones, or join by the ticket row.
    else if (!joined) buttons = {"host", "browse"};
    if (view.isHost) buttons.push_back("start");
    const std::string lower = buttons.empty() ? "ticket" : buttons[0];
    std::vector<MenuEntry> rows;
    for (int i = 0; i < 4; ++i) {
        const auto& seat = view.seats[i];
        auto e = Row("seat-" + std::to_string(i), "P" + std::to_string(i + 1), {}, lobby && joined && !seat.locked && (seat.local || !seat.occupied));
        e.hint = seat.local ? "Team" : "Sit here";
        const bool last = i + across >= 4;
        Link(e, i % across ? "seat-" + std::to_string(i - 1) : "", i % across < across - 1 ? "seat-" + std::to_string(i + 1) : "",
            i >= across ? "seat-" + std::to_string(i - across) : "", last ? (i % across < across / 2 ? "rounds" : lower) : "seat-" + std::to_string(i + across));
        rows.push_back(std::move(e));
    }
    const bool rules = view.isHost && lobby;
    rows.push_back(Value("rounds", "Rounds", std::to_string(view.rules.rounds), {}, rules));
    Link(rows.back(), {}, {}, "seat-0", "timer");
    rows.push_back(Value("timer", "Timer", view.rules.timer ? std::to_string(view.rules.timer) : "Infinite", {}, rules));
    Link(rows.back(), {}, {}, "rounds", "stage");
    rows.push_back(Value("stage", "Stage", view.stage.empty() ? "Random" : view.stage, {}, rules));
    Link(rows.back(), {}, {}, "timer", view.isHost ? "public" : "delay");
    if (view.isHost) {
        rows.push_back(Value("public", "Public", sf4e::loc::T(view.isPublic ? "common.on" : "common.off"), {}, lobby));
        Link(rows.back(), {}, {}, "stage", "delay");
    }
    // Each player's own, as in Ember: it delays only their inputs.
    rows.push_back(Value("delay", "Your delay", view.delay ? std::to_string(view.delay) + (view.delay > 1 ? " frames" : " frame") : "Auto", {}, lobby && joined));
    Link(rows.back(), {}, {}, view.isHost ? "public" : "stage", "ticket");
    for (std::size_t k = 0; k < buttons.size(); ++k) {
        const auto& id = buttons[k];
        auto e = Row(id, id == "ready" ? (view.seats[mine].ready ? "Not ready" : "Ready") : id == "team" ? "Team" : id == "stand" ? "Stand up" : id == "host" ? "Host a room" : id == "browse" ? "Browse rooms" : "Start match", {},
            lobby && (id != "start" || canStart));
        Link(e, k ? buttons[k - 1] : "rounds", k + 1 < buttons.size() ? buttons[k + 1] : "", "seat-3", "ticket");
        rows.push_back(std::move(e));
    }
    // A host whose code could not be stored shares its long ticket instead.
    const bool code = view.ticket.size() <= 14;
    rows.push_back(Row("ticket", !joined ? "Paste code and join" : code ? "Copy code" : "Copy ticket", {}, !joined || !view.ticket.empty()));
    Link(rows.back(), "stage", {}, lower == "ticket" ? "seat-3" : lower, {});

    // Before joining, hosting and pasting a ticket are all there is to do.
    if (!joined && nav_.Focus() != "host" && nav_.Focus() != "ticket") nav_.Focus("host", rows);
    MenuAction action = nav_.Update(ReadMenuInput(), rows);
    // Back on the room itself hides it; the room stays joined.
    if (action.kind == MenuAction::Close || action.kind == MenuAction::Back) out.push_back({Action::Kind::Close});
    const auto& focus = nav_.Focus();

    // Seats: four across (two under 900 px), the rules and this player's panel under them.
    const float gap = 12 * s;
    const float seatHeight = (std::min)(300 * s, (body.H() * .56f - (narrow ? gap : 0)) / (narrow ? 2 : 1));
    v2::Box seatsBox = v2::CutTop(body, seatHeight * (narrow ? 2 : 1) + (narrow ? gap : 0), 16 * s);
    const float seatWidth = (seatsBox.W() - gap * (across - 1)) / across;
    for (int i = 0; i < 4; ++i) {
        const auto& seat = view.seats[i];
        const auto& e = rows[i];
        const ImVec2 at(seatsBox.min.x + (i % across) * (seatWidth + gap), seatsBox.min.y + (i / across) * (seatHeight + gap));
        const v2::Box b{at, ImVec2(at.x + seatWidth, at.y + seatHeight)};
        const bool hovered = PressEntry(nav_, rows, e, b, action).hovered, focused = e.id == focus;
        if (seat.occupied && seat.ready && seat.mismatch.empty()) v2::Glow(d, b.min, b.max, c.ready, .35f, 12 * s, 4 * s);
        v2::CardGround(d, b, focused, hovered, seat.local);
        const v2::Box in = v2::Inset(b, 14 * s, 12 * s);
        float y = in.min.y;
        v2::SectionHeading(d, ImVec2(in.min.x, y), e.label, seat.local ? c.accent : c.muted);
        if (seat.occupied) {
            const bool differs = !seat.mismatch.empty();
            const std::string chip = differs ? "Mismatch" : seat.ready ? "Ready" : "Not ready";
            v2::Chip(d, ImVec2(in.max.x - v2::ChipWidth(chip), y - 4 * s), chip, differs ? c.danger : seat.ready ? c.ready : c.muted);
        }
        y += 26 * s;
        if (!seat.occupied) {
            v2::Text(d, ImVec2(in.min.x, y), in.W(), seat.locked ? "Locked" : "Empty seat", 20 * s, c.muted, HeadingFont());
            const char* line = seat.locked ? "Opens with 2v2" : e.enabled ? "Select to sit here" : joined ? "" : "Join a room to sit";
            v2::Text(d, ImVec2(in.min.x, y + 30 * s), in.W(), line, 15 * s, c.muted);
        } else {
            NoteUserText(seat.name);
            v2::Text(d, ImVec2(in.min.x, y), in.W(), seat.name + (seat.local ? " (you)" : ""), 20 * s, c.text, HeadingFont());
            y += 27 * s;
            v2::Text(d, ImVec2(in.min.x, y), in.W(), seat.connection, 14 * s, c.muted);
            y += 24 * s;
            const float tileWidth = (in.W() - 8 * s) * .5f, tileHeight = 108 * s;
            for (int t = 0; t < 2; ++t)
                FighterTile(d, {ImVec2(in.min.x + t * (tileWidth + 8 * s), y), ImVec2(in.min.x + t * (tileWidth + 8 * s) + tileWidth, y + tileHeight)}, seat.pick.team[t], roster, t ? "PARTNER" : "POINT");
            y += tileHeight + 10 * s;
            if (!seat.mismatch.empty()) v2::Paragraph(d, ImVec2(in.min.x, y), in.W(), seat.mismatch, 14 * s, c.danger);
        }
        if (focused) v2::Focus(d, b.min, b.max);
    }

    const float lowerHeight = (std::min)(body.H(), 250 * s);
    body.max.y = body.min.y + lowerHeight;
    const v2::Box rulesPanel = v2::Panel(d, v2::CutLeft(body, (body.W() - 16 * s) * .5f, 16 * s), "Rules", view.isHost ? "You set these" : "The host sets these");
    v2::Box rulesBody = v2::Inset(rulesPanel, 8 * s, 8 * s);
    const float ruleHeight = (std::min)(48 * s, rulesBody.H() / (view.isHost ? 5 : 4) - 4 * s);
    for (const char* id : {"rounds", "timer", "stage", "public", "delay"})
        if (id != std::string("public") || view.isHost) ValueRow(d, nav_, rows, Find(rows, id), v2::CutTop(rulesBody, ruleHeight, 4 * s), action);
    v2::Box own = v2::Inset(v2::Panel(d, body, mine >= 0 ? "Your seat" : "Room", mine >= 0 ? view.seats[mine].name.c_str() : nullptr), 16 * s, 12 * s);
    const v2::Box buttonLine = v2::CutTop(own, 48 * s, 14 * s);
    if (buttons.empty()) v2::Text(d, ImVec2(buttonLine.min.x, buttonLine.min.y + 14 * s), buttonLine.W(), joined ? "Pick a free seat to play." : "Browse the public rooms, or paste a host's code.", 16 * s, c.muted);
    const float buttonWidth = buttons.empty() ? 0 : (buttonLine.W() - 8 * s * (buttons.size() - 1)) / buttons.size();
    for (std::size_t k = 0; k < buttons.size(); ++k) {
        const float x = buttonLine.min.x + k * (buttonWidth + 8 * s);
        const bool primary = buttons[k] == "host" || buttons[k] == (view.isHost && canStart ? "start" : "ready");
        ButtonRow(d, nav_, rows, Find(rows, buttons[k]), {ImVec2(x, buttonLine.min.y), ImVec2(x + buttonWidth, buttonLine.max.y)}, action,
            primary ? v2::ButtonKind::Primary : v2::ButtonKind::Secondary);
    }
    v2::SectionHeading(d, own.min, code ? "Room code" : "Ticket");
    own.min.y += 22 * s;
    v2::Box ticketLine = v2::CutTop(own, 48 * s);
    const v2::Box ticketButton = v2::CutRight(ticketLine, (std::min)(240 * s, ticketLine.W() * .5f), 12 * s);
    v2::Text(d, ImVec2(ticketLine.min.x, ticketLine.min.y + 15 * s), ticketLine.W(), joined ? view.ticket : "No room joined", 15 * s, joined ? c.text : c.muted);
    ButtonRow(d, nav_, rows, rows.back(), ticketButton, action, v2::ButtonKind::Secondary);

    Hints(bar, nav_, rows, action, "Back", view.status, view.phase == Phase::Lobby ? c.muted : c.ready);

    // What the rows did.
    const auto step = [](const std::vector<int>& values, int now, int delta) {
        const auto at = std::find(values.begin(), values.end(), now);
        const int i = at == values.end() ? 0 : static_cast<int>(at - values.begin());
        return values[(std::max)(0, (std::min)(static_cast<int>(values.size()) - 1, i + delta))];
    };
    if (action.kind == MenuAction::Adjust && action.id == "delay") { Action a{Action::Kind::SetDelay}; a.delay = step({0, 1, 2, 3, 4, 5}, view.delay, action.delta); out.push_back(a); }
    if (action.kind == MenuAction::Adjust && action.id == "public") { Action a{Action::Kind::SetPublic}; a.ready = !view.isPublic; out.push_back(a); }
    if (action.kind == MenuAction::Adjust && rules) {
        auto r = view.rules;
        if (action.id == "rounds") r.rounds = step({1, 3, 5}, r.rounds, action.delta);
        if (action.id == "timer") r.timer = step({60, 99, 0}, r.timer, action.delta);
        if (action.id == "stage" && !stages.empty()) {
            const auto at = std::find(stages.begin(), stages.end(), view.stage);
            const int i = at == stages.end() ? 0 : static_cast<int>(at - stages.begin());
            const int n = static_cast<int>(stages.size());
            out.push_back({Action::Kind::SetStage, -1, {}, {}, false, stages[((i + action.delta) % n + n) % n]});
        } else if (r.rounds != view.rules.rounds || r.timer != view.rules.timer) out.push_back({Action::Kind::SetRules, -1, {}, r});
    }
    if (action.kind != MenuAction::Activate) return;
    if (action.id.compare(0, 5, "seat-") == 0) {
        const int i = action.id[5] - '0';
        if (view.seats[i].local) OpenPicker(i, view.seats[i].pick);
        else out.push_back({Action::Kind::Sit, i});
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

void RoomScreen::DrawBrowse(const RoomView& view, std::vector<Action>& out) {
    const float s = Scale();
    const auto& c = v2::Colors();
    auto* d = ImGui::GetWindowDrawList();
    v2::Box bar;
    v2::Box body = Frame("Public rooms", "Room \xC2\xB7 Browse", {}, bar);
    const int count = static_cast<int>(view.rooms.size());
    const auto room = [](int i) { return "room-" + std::to_string(i); };
    std::vector<MenuEntry> rows;
    rows.push_back(Row("refresh", view.listing ? "Refreshing..." : "Refresh", {}, !view.listing));
    Link(rows.back(), {}, {}, {}, count ? room(0) : "");
    for (int i = 0; i < count; ++i) {
        const auto& r = view.rooms[i];
        auto e = Row(room(i), (r.name.empty() ? "Unnamed room" : r.name) + (r.version == view.version ? "" : Dot + std::string("other version")), {}, r.players < r.capacity);
        e.value = std::to_string(r.players) + "/" + std::to_string(r.capacity);
        e.userText = true;
        e.hint = "Join";
        Link(e, {}, {}, i ? room(i - 1) : "refresh", i + 1 < count ? room(i + 1) : "");
        rows.push_back(std::move(e));
    }
    MenuAction action = nav_.Update(ReadMenuInput(), rows);

    ButtonRow(d, nav_, rows, rows[0], v2::CutLeft(v2::CutTop(body, 48 * s, 14 * s), 240 * s), action, v2::ButtonKind::Secondary);
    if (!count) v2::Text(d, body.min, body.W(), view.listing ? "Looking for rooms..." : "No public rooms right now.", 16 * s, c.muted);
    // ponytail: no scrolling; rooms past the screen's bottom are not drawn (still reachable with the pad).
    for (int i = 0; i < count && body.H() >= 48 * s; ++i) {
        NoteUserText(view.rooms[i].name);
        ValueRow(d, nav_, rows, rows[1 + i], v2::CutTop(body, 48 * s, 4 * s), action);
    }
    Hints(bar, nav_, rows, action, "Back", count ? std::to_string(count) + " open" : "", c.muted);

    if (action.kind != MenuAction::Activate) return;
    if (action.id == "refresh") out.push_back({Action::Kind::Browse});
    else if (action.id.compare(0, 5, "room-") == 0) {
        out.push_back({Action::Kind::PasteTicket, -1, {}, {}, false, view.rooms[std::stoi(action.id.substr(5))].code});
        nav_.Return();
    }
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
        if (action.id == "costume") f.costume = ((f.costume + action.delta) % Costumes + Costumes) % Costumes;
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
        // Point picked: the partner is next.
        if (slot_ == 0) { slot_ = 1; nav_.Focus("slot-1", rows); }
    } else if (action.id == "done") {
        out.push_back({Action::Kind::SetPick, seat_, pick_});
        nav_.Return();
    }
}
} }
