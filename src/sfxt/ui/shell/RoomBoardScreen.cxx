// The room board (ROOM_CONNECT_UX §5.3.5-6) and the host's table options: one table shaped like the native flow. A row
// per member with where the game's flow has them (the stage chip), the line or the 2v2 teams, the running match, Ready as
// the one primary action, and the blockers as banners. While FLOW takes this machine into the game's lobby the board
// stays up and its chips move (the handoff is a board state); the game's own screens take over once the match starts.
#include "SfxtShell.hxx"
#include "../EmberSettings.hxx"

#include <common/InputDelay.hxx>
#include <common/Localization.hxx>
#include <ui/RoomCards.hxx>
#include <ui/Theme.hxx>
#include <ui/V2.hxx>

#include <imgui.h>

#include <algorithm>
#include <functional>
#include <string>
#include <vector>

namespace sfxt::shell {
namespace kit = sf4e::ui;
namespace v2 = sf4e::ui::v2;

namespace {

const char* const kDot = " \xC2\xB7 ";

std::string OnOff(bool on) { return sf4e::loc::T(on ? "common.on" : "common.off"); }

// A member's ping as the kit's tags show one, from the band the native room gave it (native::PingOf).
kit::LatencyMark Latency(const MemberRow& m) {
	kit::LatencyMark mark;
	if (m.ping == ui::PingBand::Measuring) {
		mark.text = "...";
		mark.tip = "Measuring the ping";
	} else if (m.ping != ui::PingBand::None && m.rttMs >= 0) {
		mark.text = mark.routed = std::to_string(m.rttMs) + " ms";
		mark.tip = "Round trip to this member, as the bridge measures it";
		mark.color = ToneInk(m.ping == ui::PingBand::Good ? Tone::Success : m.ping == ui::PingBand::Fair ? Tone::Pending : Tone::Error);
	}
	return mark;
}

const kit::MenuEntry* Find(const std::vector<kit::MenuEntry>& rows, const std::string& id) {
	const auto at = std::find_if(rows.begin(), rows.end(), [&](const kit::MenuEntry& e) { return e.id == id; });
	return at == rows.end() ? nullptr : &*at;
}

// The board's and its table options' eyebrow: the code when it is a short one.
std::string RoomEyebrow(const Board& b) {
	return b.code.empty() ? "ROOM" : b.code.size() <= ui::kShortCodeMax ? "ROOM \xC2\xB7 " + b.code : "ROOM \xC2\xB7 TICKET";
}

std::string MemberName(const Board& b, int id) {
	for (const MemberRow& m : b.members)
		if (m.id == id) return m.name;
	return "open";
}

} // namespace

std::vector<kit::MenuEntry> MemberRows(const Board& board) {
	std::vector<kit::MenuEntry> rows;
	for (const MemberRow& m : board.members) {
		std::string detail = m.host ? "host" : "";
		const auto add = [&](const std::string& part) { detail += (detail.empty() ? "" : kDot) + part; };
		if (m.seat >= 0) add("P" + std::to_string(m.seat + 1));
		else if (m.place >= 0) add(std::to_string(m.place + 1) + " in line");
		else if (m.role == room::Role::Watch) add("watches");
		if (m.ready) add("ready");
		add("delay " + DelayWord(m.delay));
		if (m.rttMs >= 0) add(std::to_string(m.rttMs) + " ms");
		const std::string stage = m.stage ? StageWord(*m.stage) : m.compatible ? "" : "different game data";
		auto e = kit::InfoRow("member-" + std::to_string(m.id), m.self ? m.name + " (you)" : m.name, stage, detail);
		e.userText = true;
		e.key = static_cast<std::uint64_t>(m.id < 0 ? 0 : m.id);
		rows.push_back(std::move(e));
	}
	return rows;
}

std::vector<kit::MenuEntry> BoardRows(const Board& b) {
	const bool lobby = b.phase == room::Phase::Lobby, seated = b.selfIn && b.selfSeat >= 0;
	std::vector<kit::MenuEntry> rows;
	auto ready = kit::Row("ready", b.selfReady ? "Not ready" : "Ready",
	                      seated ? "Ready: the match starts when everyone in it is ready. The game's own lobby Ready is pressed for you."
	                             : "Ready is for the players at the table: you are in the line, or you watch.",
	                      seated && lobby && b.selfCompatible);
	ready.hint = b.selfReady ? "Not ready" : "Ready";
	rows.push_back(std::move(ready));
	// The code to share, right after Ready: the short code, or the ticket while the code service has not answered.
	if (!b.code.empty()) {
		auto copy = kit::Row("copy", b.code.size() <= ui::kShortCodeMax ? "Copy code" : "Copy ticket",
		                     "Puts it on the clipboard, to send to the players you want in the room.");
		copy.hint = "Copy";
		rows.push_back(std::move(copy));
	}
	rows.push_back(kit::Value("delay", "Your input delay", DelayWord(b.selfDelay),
	                          "Auto, or the frames added to your own inputs. It goes to the room at once, your Ready kept.",
	                          b.selfIn && !b.selfFights && b.selfCompatible));
	rows.push_back(kit::Value("role", "Play or watch", b.selfRole == room::Role::Watch ? "Watch" : "Play",
	                          "Play: you stand in the line for a seat. Watch: you only watch the room's matches.", b.selfIn));
	if (b.isHost) {
		rows.push_back(kit::Row("options", "Table options", "The table's rules: mode, rotation, the set, rounds and timer."));
		rows.push_back(kit::Value("public", "List publicly", OnOff(b.listed), "Public rooms lists this room under your name.", !b.hub));
	}
	rows.push_back(kit::ConfirmRow("leave", b.isHost ? "Close room" : "Leave room",
	                               b.isHost ? "Close the room for everyone in it." : "Leave the room and stop its bridge.", b.canLeave));
	return rows;
}

std::vector<kit::MenuEntry> TableOptionRows(const Board& board, const room::Rules& rules) {
	const bool edit = board.isHost && board.phase == room::Phase::Lobby;
	std::vector<kit::MenuEntry> rows;
	for (kit::MenuEntry& e : CreateRows(rules, board.listed)) {
		if (e.id == "host" || (e.id == "visibility" && !board.isHost)) continue;
		if (e.id == "visibility") e.enabled = !board.hub;
		else if (!edit) e = kit::ReadOnlyValue(e.id, e.label, e.value, board.isHost ? "The rules wait for the match to end." : "The host's rules.");
		rows.push_back(std::move(e));
	}
	if (board.isHost) rows.push_back(kit::ConfirmRow("close-room", "Close room", "Close the room for everyone in it.", board.canLeave));
	return rows;
}

void Shell::BoardScreen(const Model& m, bool input, Effects& out) {
	const Board board = m.state ? BuildBoard(*m.state, m.self, m.nv, m.in, m.facts) : PresenceBoard(m.nv, m.in, m.facts);
	const auto& p = m.online.Preferences();
	// The player's delay choice goes to the room once it has this machine (SF4 Ember's Ready carries it; here the board
	// shows it from the start).
	if (input && !delaySent_)
		if (const room::Member* me = m.DelayMember()) {
			delaySent_ = true;
			if (ember::settings::RoomDelay(p) != me->delay) m.client->SetReady(me->ready, ember::settings::RoomDelay(p));
		}
	std::vector<kit::MenuEntry> rows = MemberRows(board);
	for (kit::MenuEntry& e : BoardRows(board)) rows.push_back(std::move(e));
	if (lastScreen_ != kRoom && lastScreen_ != kRoomOptions) menu_.navigation.Prefer("ready");

	const auto& c = v2::Colors();
	menu_.eyebrow = RoomEyebrow(board);
	if (board.isHost) menu_.headerChips.push_back({"HOST", c.accentLight});
	if (board.phase == room::Phase::Playing) menu_.headerChips.push_back({"LIVE", c.live});
	if (board.listed) menu_.headerChips.push_back({"PUBLIC", c.accent});
	std::string title = "Room";
	for (const MemberRow& r : board.members)
		if (r.host) title = r.name + "'s room";
	kit::NoteUserText(title);

	// The hint bar's status: a copy just made, what Ready does, or what the table waits for; never the game lobby's own
	// Ready.
	std::string status;
	if (copiedUntil_ && ImGui::GetTime() >= copiedUntil_) {
		notice_.clear();
		copiedUntil_ = 0;
	}
	if (!notice_.empty()) status = notice_;
	else if (!m.in.seated && !board.hub) status = m.nv.status;
	else if (board.phase == room::Phase::Playing)
		status = board.selfFights           ? "Your match is on: the game's own screens take it from here."
		         : board.strip.watchingHere ? "Watching match " + std::to_string(board.strip.id) + " live."
		                                    : "Match " + std::to_string(board.strip.id) + " is on.";
	else if (board.selfSeat >= 0)
		status = board.startBlocker == room::Refusal::SeatsOpen || board.startBlocker == room::Refusal::SameFighter
		             ? std::string("Waiting: ") + room::Why(board.startBlocker) + "."
		             : "Ready \xE2\x80\x94 the match starts when everyone in it is ready.";
	else if (!board.selfPlaceLine.empty()) status = board.selfPlaceLine + ".";
	else if (board.selfRole == room::Role::Watch) status = "You watch the room's matches.";

	const kit::GameMenu::Body body = [&](const std::vector<kit::MenuEntry>& entries, kit::MenuNavigation& nav, kit::MenuAction& action, float,
	                                     const kit::MenuVisualFeedback& feedback) { DrawBoard(board, entries, nav, action, feedback); };
	const kit::MenuAction a = menu_.Draw(title.c_str(), rows, status.c_str(), {}, 1, {}, body);
	if (!input || Closed(m, a, out) || !m.client) return;
	if (a.kind == kit::MenuAction::Activate) {
		if (a.id == "ready" && board.selfIn) m.client->SetReady(!board.selfReady, ember::settings::RoomDelay(p));
		else if (a.id == "copy" && !board.code.empty()) {
			ImGui::SetClipboardText(board.code.c_str());
			notice_ = board.code.size() <= ui::kShortCodeMax ? "Code copied: send it to the players you want in the room."
			                                                  : "Ticket copied: send it to the players you want in the room.";
			copiedUntil_ = ImGui::GetTime() + 3;
		} else if (a.id == "options") menu_.navigation.Push(kRoomOptions);
		else if (a.id == "leave") Lifecycle(m, {ui::NativeAction::Kind::Leave}, out);
	} else if (a.kind == kit::MenuAction::Adjust) {
		if (a.id == "delay") {
			// SF4 Ember's delay row (ApplyDelay): Auto before the smallest delay; the choice is the player's setting and
			// goes to the room at once, the ready flag kept.
			auto next = p;
			const int step = sf4e::StepInputDelay(next.autoInputDelay, next.inputDelay, a.delta);
			next.autoInputDelay = step == sf4e::AutoInputDelayChoice;
			if (!next.autoInputDelay) next.inputDelay = step;
			if (next.autoInputDelay == p.autoInputDelay && next.inputDelay == p.inputDelay) return;
			Save(m, next);
			if (const room::Member* me = m.DelayMember()) m.client->SetReady(me->ready, ember::settings::RoomDelay(next));
		} else if (a.id == "role") {
			m.client->SetRole(a.delta > 0 ? room::Role::Watch : room::Role::Play);
		} else if (a.id == "public") {
			m.client->SetListed(a.delta > 0);
		}
	}
}

void Shell::OptionsScreen(const Model& m, bool input, Effects& out) {
	if (!m.state) {
		menu_.navigation.Return();
		return;
	}
	const Board board = BuildBoard(*m.state, m.self, m.nv, m.in, m.facts);
	const std::vector<kit::MenuEntry> rows = TableOptionRows(board, m.state->rules);
	const bool edit = board.isHost && board.phase == room::Phase::Lobby;
	const std::string status = edit ? "Changes apply at once; the players get ready again for the new rules."
	                           : board.isHost ? "The rules wait for the match to end."
	                                          : "The host's rules.";
	menu_.eyebrow = RoomEyebrow(board);
	const kit::MenuAction a = menu_.Draw("Table options", rows, status.c_str());
	if (!input || Closed(m, a, out) || !m.client || !board.isHost) return;
	if (a.kind == kit::MenuAction::Adjust) {
		if (a.id == "visibility") {
			m.client->SetListed(a.delta > 0);
		} else if (edit) {
			room::Rules rules = m.state->rules;
			if (AdjustRules(rules, a.id, a.delta) && rules != m.state->rules) m.client->SetRules(rules);
		}
	} else if (a.kind == kit::MenuAction::Activate && a.id == "close-room") {
		Lifecycle(m, {ui::NativeAction::Kind::Leave}, out);
	}
}

void Shell::DrawBoard(const Board& b, const std::vector<kit::MenuEntry>& rows, kit::MenuNavigation& nav, kit::MenuAction& action,
                      const kit::MenuVisualFeedback& feedback) {
	const float s = kit::Scale(), gap = 12 * s, rowHeight = 52 * s, chipHeight = v2::ChipFont() + 8 * s;
	const auto& c = v2::Colors();
	ImDrawList* d = ImGui::GetWindowDrawList();
	const ImVec2 origin = ImGui::GetCursorScreenPos();
	const float width = ImGui::GetContentRegionAvail().x;
	// The panels stand side by side but read as one column: past a panel's last row the pad goes on to the next.
	nav.SetEdge(kit::MenuEdge::Flow);
	const std::string focus = nav.Focus();
	const bool changed = focus != boardFocus_;
	boardFocus_ = focus;
	// A panel around what `content` draws at its body's top-left in its width (returning its height): the content on a
	// layer over the panel, so the panel can be sized to it.
	const auto panel = [&](ImVec2 at, float w, const std::string& title, const std::string& trailing, const std::function<float(ImVec2, float)>& content) {
		ImDrawListSplitter layers;
		layers.Split(d, 2);
		layers.SetCurrentChannel(d, 1);
		const float h = content(ImVec2(at.x + 12 * s, at.y + 52 * s), w - 24 * s);
		layers.SetCurrentChannel(d, 0);
		const v2::Box box{at, ImVec2(at.x + w, at.y + 52 * s + h + 12 * s)};
		v2::Panel(d, box, title.c_str(), trailing.empty() ? nullptr : trailing.c_str());
		layers.Merge(d);
		return box.max.y;
	};
	const auto line = [&](ImVec2 at, float w, const std::string& text, ImU32 tone, float size) {
		v2::Text(d, at, w, text, size, tone);
		return size * 1.45f;
	};

	// The banners, worst first, each on its tone's edge.
	float y = origin.y;
	for (const Banner& banner : b.banners) {
		ImDrawListSplitter layers;
		layers.Split(d, 2);
		layers.SetCurrentChannel(d, 1);
		const ImU32 tone = banner.tone == Tone::Neutral ? c.text : ToneInk(banner.tone);
		const float h = v2::Paragraph(d, ImVec2(origin.x + 20 * s, y + 10 * s), width - 32 * s, banner.text, 16 * s, tone);
		layers.SetCurrentChannel(d, 0);
		const v2::Box box{ImVec2(origin.x, y), ImVec2(origin.x + width, y + h + 20 * s)};
		v2::CardGround(d, box, false, false);
		d->AddRectFilled(box.min, ImVec2(box.min.x + 4 * s, box.max.y), banner.tone == Tone::Neutral ? c.accent : tone);
		layers.Merge(d);
		y = box.max.y + 8 * s;
	}
	if (!b.banners.empty()) y += 4 * s;

	const bool across = !v2::Narrow(width, s) && width >= 860 * s;
	const float left = across ? (width - gap) * .56f : width;

	// The members: name, ping, where the game's flow has them, ready, delay.
	const float membersEnd = panel(ImVec2(origin.x, y), left, "Members", std::to_string(b.members.size()) + " of " + std::to_string(room::kMaxMembers),
	    [&](ImVec2 at, float w) {
		    float ry = at.y;
		    for (const MemberRow& m : b.members) {
			    const kit::MenuEntry* e = Find(rows, "member-" + std::to_string(m.id));
			    const v2::Box row{ImVec2(at.x, ry), ImVec2(at.x + w, ry + rowHeight)};
			    ry = row.max.y + 4 * s;
			    const bool focused = e && focus == e->id;
			    const bool hovered = e && kit::PressEntry(nav, rows, *e, row, action, changed && focused).hovered;
			    v2::RowGround(d, row, focused, hovered);
			    const float chipY = row.min.y + (rowHeight - chipHeight) * .5f;
			    float right = row.max.x - 12 * s;
			    const auto chip = [&](const std::string& text, ImU32 tone) {
				    right -= v2::ChipWidth(text);
				    v2::Chip(d, ImVec2(right, chipY), text, tone);
				    right -= 8 * s;
			    };
			    if (b.phase == room::Phase::Lobby || m.stage) chip(DelayWord(m.delay), c.muted);
			    if (m.ready) chip("ready", c.ready);
			    if (m.stage) chip(StageWord(*m.stage), *m.stage == Stage::Fighting ? c.live : ToneInk(StageTone(*m.stage)));
			    else if (!m.compatible) chip("different game data", ToneInk(Tone::Error));
			    v2::TagView tag;
			    tag.name = m.self ? m.name + " (you)" : m.name;
			    tag.status = m.host ? "host" : "";
			    tag.ping = Latency(m);
			    kit::NoteUserText(tag.name);
			    const float tagLine = (std::max)(ImGui::GetFontSize(), chipHeight);
			    v2::Tag(d, ImVec2(row.min.x + 12 * s, row.min.y + (rowHeight - tagLine) * .5f), (std::max)(0.f, right - row.min.x - 20 * s), tag, v2::TagSize::S);
			    if (focused) v2::Focus(d, row.min, row.max);
		    }
		    return b.members.empty() ? line(at, w, "Nobody is in the room yet.", c.muted, 16 * s) : ry - at.y - 4 * s;
	    });

	// Beside them (under them on a narrow screen): the code to share, the line or the teams, the running match.
	const float sx = across ? origin.x + left + gap : origin.x, sw = across ? width - left - gap : width;
	float sy = across ? y : membersEnd + gap;
	if (!b.code.empty())
		sy = panel(ImVec2(sx, sy), sw, "Room code", "", [&](ImVec2 at, float w) {
			     float h = line(at, w, b.code, c.text, 22 * s);
			     if (!b.codeNote.empty()) h += v2::Paragraph(d, ImVec2(at.x, at.y + h), w, b.codeNote, 14 * s, c.muted);
			     return h;
		     }) + gap;
	if (b.rules.mode == room::Mode::Pairs) {
		sy = panel(ImVec2(sx, sy), sw, "Teams", ModeWord(b.rules.mode), [&](ImVec2 at, float w) {
			     float h = 0;
			     for (int side = 0; side < 2; ++side) {
				     const TeamView& team = b.teams[side];
				     const std::string names = MemberName(b, team.members[0]) + " & " + MemberName(b, team.members[1]);
				     const char* progress = FormTeamWord(team.progress);
				     const float chip = *progress ? v2::ChipWidth(progress) + 8 * s : 0;
				     line(ImVec2(at.x, at.y + h), w - chip, "Side " + std::to_string(side + 1) + ": " + names, c.text, 16 * s);
				     if (*progress)
					     v2::Chip(d, ImVec2(at.x + w - chip + 8 * s, at.y + h), progress, team.progress == FormTeam::Formed ? c.ready : ToneInk(Tone::Pending));
				     h += (std::max)(16 * s * 1.45f, chipHeight) + 6 * s;
			     }
			     return h;
		     }) + gap;
	} else {
		sy = panel(ImVec2(sx, sy), sw, "Line", b.line.empty() ? "" : std::to_string(b.line.size()) + " waiting", [&](ImVec2 at, float w) {
			     const int seats = room::SeatsIn(b.rules.mode);
			     std::string table;
			     for (int seat = 0; seat < seats; ++seat) {
				     std::string name = "open";
				     for (const MemberRow& m : b.members)
					     if (m.seat == seat) name = m.name;
				     table += (seat ? "  vs  " : "") + name;
			     }
			     float h = line(at, w, "At the table: " + table, c.text, 16 * s);
			     if (b.line.empty()) h += line(ImVec2(at.x, at.y + h), w, "Nobody waits.", c.muted, 16 * s);
			     for (const LineEntry& next : b.line)
				     h += line(ImVec2(at.x, at.y + h), w, std::to_string(next.place + 1) + ". " + next.name, c.text, 16 * s);
			     if (!b.selfPlaceLine.empty()) h += line(ImVec2(at.x, at.y + h), w, b.selfPlaceLine, c.accentLight, 16 * s);
			     return h;
		     }) + gap;
	}
	if (b.strip.running)
		sy = panel(ImVec2(sx, sy), sw, "Match " + std::to_string(b.strip.id), b.strip.watchingHere ? "Watching live" : "", [&](ImVec2 at, float w) {
			     float h = line(at, w, b.strip.side1 + "  vs  " + b.strip.side2, c.text, 20 * s);
			     float x = at.x;
			     x += v2::Chip(d, ImVec2(x, at.y + h), std::to_string(b.strip.score[0]) + " - " + std::to_string(b.strip.score[1]), c.muted) + 8 * s;
			     if (b.strip.watchingHere) v2::Chip(d, ImVec2(x, at.y + h), "Watching live", c.live);
			     return h + chipHeight;
		     }) + gap;

	// The actions under both: this player's rows, then the buttons with Ready the one primary.
	float ay = (std::max)(membersEnd + gap, across ? sy : 0.f);
	std::vector<const kit::MenuEntry*> values, buttons;
	for (const char* id : {"delay", "role", "public"})
		if (const kit::MenuEntry* e = Find(rows, id)) values.push_back(e);
	for (const char* id : {"ready", "options", "leave"})
		if (const kit::MenuEntry* e = Find(rows, id)) buttons.push_back(e);
	const float valueWidth = across ? (width - gap) * .5f : width;
	const v2::Box column{ImVec2(origin.x, ay), ImVec2(origin.x + width, ay + 400 * s)};
	// Two to a line when there is room.
	float rowEnd = ay;
	for (std::size_t i = 0; i < values.size(); ++i) {
		const float x = origin.x + (across && i % 2 ? valueWidth + gap : 0);
		const kit::BoardRowHit hit = menu_.DrawBoardRow(rows, *values[i], ImVec2(x, ay), valueWidth, action,
		                                                {column, feedback.Enabled(*values[i]), changed && focus == values[i]->id});
		rowEnd = (std::max)(rowEnd, hit.box.max.y);
		if (!across || i % 2 || i + 1 == values.size()) ay = rowEnd + 4 * s;
	}
	ay += 8 * s;
	std::vector<float> need;
	for (const kit::MenuEntry* e : buttons) need.push_back((std::max)(200 * s, ImGui::CalcTextSize(e->label.c_str()).x + 64 * s));
	const int lines = v2::BarLines(width, need, gap);
	const v2::Box bar{ImVec2(origin.x, ay), ImVec2(origin.x + width, ay + lines * 48 * s + (lines - 1) * gap)};
	const std::vector<v2::Box> places = v2::BarPlaces(bar, need, gap, lines, 48 * s);
	for (std::size_t i = 0; i < buttons.size() && i < places.size(); ++i) {
		const kit::MenuEntry& e = *buttons[i];
		const v2::ButtonKind kind = e.id == "ready" ? v2::ButtonKind::Primary : e.id == "leave" ? v2::ButtonKind::Danger : v2::ButtonKind::Secondary;
		const bool hovered = kit::PressEntry(nav, rows, e, places[i], action, changed && focus == e.id).hovered;
		v2::Button(d, places[i], e.label, kind, focus == e.id, hovered, feedback.Enabled(e));
	}
	ImGui::SetCursorScreenPos(ImVec2(origin.x, bar.max.y + 8 * s));
	ImGui::Dummy(ImVec2(width, 0));
}

} // namespace sfxt::shell
