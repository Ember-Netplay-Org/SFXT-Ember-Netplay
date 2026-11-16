// Create (ROOM_CONNECT_UX §5.3.2): exactly the rules the native mode takes, and whether the room is listed. No table
// count, no fighter select, no tournament rows.
#include "SfxtShell.hxx"

#include <algorithm>
#include <iterator>
#include <vector>

namespace sfxt::shell {
namespace kit = sf4e::ui;

std::vector<kit::MenuEntry> CreateRows(const room::Rules& d, bool wantPublic) {
	auto host = kit::Row("host", "Create the room", "Open the room; its board shows the code to share.");
	host.hint = "Create";
	// No mode row: the game's built-in Endless lobby decides the pairing itself (it pairs the first two units, and Form
	// Team makes a 2v2), so a player only opens a room; the room keeps room::Rules{}.mode untouched.
	return {kit::Value("rotation", "Rotation", RotationWord(d.rotation), "Who keeps their seat after a set; the others go to the back of the line."),
	        kit::Value("first-to", "Set", "First to " + std::to_string(d.firstTo), "A set ends when one side has won this many games; then the rotation."),
	        kit::Value("rounds", "Rounds", std::to_string(d.rounds), "Rounds to win a game."),
	        kit::Value("timer", "Timer", TimerWord(d.timer), "Each round's time."),
	        kit::Value("visibility", "Visibility", wantPublic ? "Public" : "Private",
	                   "Public lists the room under your name in Public rooms; anyone with the code joins either."),
	        std::move(host)};
}

bool AdjustRules(room::Rules& d, const std::string& id, int delta) {
	if (id == "rotation") kit::Step(d.rotation, {0, 1, 2}, delta);
	else if (id == "first-to") d.firstTo = (std::max)(1, (std::min)(room::kMaxFirstTo, d.firstTo + delta));
	else if (id == "rounds") kit::Step(d.rounds, std::vector<int>(std::begin(room::kRoundCounts), std::end(room::kRoundCounts)), delta);
	else if (id == "timer") kit::Step(d.timer, std::vector<int>(std::begin(room::kTimers), std::end(room::kTimers)), delta);
	else return false;
	return true;
}

void Shell::CreateScreen(const Model& m, bool input, Effects& out) {
	const auto& p = m.online.Preferences();
	if (lastScreen_ != kCreate) {
		draft_ = room::Rules{};
		wantPublic_ = p.roomPublic;
	}
	const std::string blocked = EntryBlocker(m.in);
	std::vector<kit::MenuEntry> rows = CreateRows(draft_, wantPublic_);
	if (!blocked.empty()) {
		rows.back().enabled = false;
		rows.back().detail = blocked;
	}
	const std::string status = !notice_.empty() ? notice_ : blocked;
	menu_.eyebrow = "Online play";
	const kit::MenuAction a = menu_.Draw("Create", rows, status.c_str(), {}, 1, {}, {}, false, 100, status.empty() ? kit::Tone::Neutral : kit::Tone::Error);
	if (!input || Closed(m, a, out)) return;
	if (a.kind == kit::MenuAction::Adjust) {
		if (a.id != "visibility") {
			AdjustRules(draft_, a.id, a.delta);
			return;
		}
		// Create's visibility is the player's default for the next room too, as SF4 Ember's Create keeps it.
		wantPublic_ = a.delta > 0;
		if (p.roomPublic != wantPublic_) {
			auto next = p;
			next.roomPublic = wantPublic_;
			Save(m, next);
		}
		return;
	}
	if (a.kind != kit::MenuAction::Activate || a.id != "host") return;
	// Whose delay the fighters play at, as Create's defaults say: Own unless Shared.
	room::Rules rules = draft_;
	rules.delay = ember::DelayPolicyOf(p.roomDelayPolicy);
	const std::size_t before = out.size();
	Lifecycle(m, {ui::NativeAction::Kind::Host}, out);
	if (out.size() == before) return;
	// The room exists from here (Online::Lifecycle opened the host's side); listed at once, RoomLink says the bridge's
	// `!public` words once the bridge seats this host.
	if (room::Client* c = m.online.Client(); c && c->IsHost()) {
		c->SetRules(rules);
		c->SetListed(wantPublic_);
	}
}

} // namespace sfxt::shell
