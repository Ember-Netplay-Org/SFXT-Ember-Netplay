// Join (ROOM_CONNECT_UX §5.3.3): one code box (the V2 on-screen keyboard with a pad), the last room in it, the live
// connect line while the bridge finds the host, and its failures in plain words.
#include "SfxtShell.hxx"

#include <vector>

namespace sfxt::shell {
namespace kit = sf4e::ui;

std::vector<kit::MenuEntry> JoinRows(const std::string& code, bool enabled) {
	auto box = kit::TextRow("code", "Room code", code, kMaxCodeBytes, enabled);
	box.detail = "The code the host shares from their room board. With a pad, Select opens the on-screen keyboard.";
	auto join = kit::Row("join", "Join", code.empty() ? "Type the room's code first." : "Join the room with this code.", enabled && !code.empty());
	join.hint = "Join";
	return {std::move(box), std::move(join)};
}

void Shell::JoinScreen(const Model& m, bool input, Effects& out) {
	// A join under way: the client is there, the host's state is not yet.
	const bool joining = m.client && !m.InRoom();
	if (lastScreen_ != kJoin && !joining) joinDraft_ = m.online.LastRoom();
	const JoinLine line = JoinStatus(m.in, m.online.ClosedWhy());
	if (joinOutcome_.Step(joining, line)) joinDraft_ = m.online.LastRoom(); // a dead code is gone from the box (A2)
	const std::string blocked = EntryBlocker(m.in);
	std::vector<kit::MenuEntry> rows = JoinRows(joinDraft_, blocked.empty() && !joining);
	if (joining) rows.push_back(kit::Row("leave", "Stop joining", "Leave this room and stop its bridge.", m.nv.canLeave));
	std::string status;
	Tone tone = Tone::Neutral;
	if (joining) {
		status = line.tone == Tone::Error ? line.text : m.nv.status;
		tone = line.tone;
	} else if (!joinOutcome_.failure.empty()) {
		status = joinOutcome_.failure;
		tone = Tone::Error;
	} else if (!notice_.empty()) {
		status = notice_;
		tone = Tone::Error;
	} else if (!blocked.empty()) {
		status = blocked;
		tone = Tone::Pending;
	}
	menu_.eyebrow = "Online play";
	const kit::MenuAction a = menu_.Draw("Join", rows, status.c_str(), {}, 1, {}, {}, false, 100, KitTone(tone));
	if (!input || Closed(m, a, out)) return;
	if (a.kind == kit::MenuAction::TextAccepted && a.id == "code") {
		joinDraft_ = a.text;
		joinOutcome_.Clear();
	} else if (a.kind == kit::MenuAction::Activate && a.id == "join") {
		joinOutcome_.Clear();
		Lifecycle(m, {ui::NativeAction::Kind::Join, joinDraft_}, out);
	}
	else if (a.kind == kit::MenuAction::Activate && a.id == "leave") Lifecycle(m, {ui::NativeAction::Kind::Leave}, out);
}

} // namespace sfxt::shell
