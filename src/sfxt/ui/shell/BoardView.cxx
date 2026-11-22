// SFxT's own screens' views (BoardView.hxx).
#include "BoardView.hxx"

#include <algorithm>
#include <cctype>

namespace sfxt::shell {
namespace {

using native::NetFault;

std::string Capitalised(std::string text) {
	if (!text.empty()) text[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(text[0])));
	return text;
}

std::string NameIn(const room::State& s, int id) {
	const room::Member* m = s.Find(id);
	return m ? m->name : std::string();
}

bool InLobby(const StageFacts& facts, int id) { return id >= 0 && id < room::kMaxMembers && facts.inLobby[id]; }

const ui::NativeMember* NativeAt(const ui::NativeRoomView& nv, int seat) {
	for (const ui::NativeMember& m : nv.members)
		if (m.seat == seat) return &m;
	return nullptr;
}

// One side's fighters by name, in slot order, each once.
std::string SideNames(const room::State& s, const room::Match& match, int side) {
	std::string names;
	std::vector<int> seen;
	for (int slot = side * 2; slot < side * 2 + 2; ++slot) {
		const int id = match.slots[slot].member;
		if (id == room::kNoMember || std::find(seen.begin(), seen.end(), id) != seen.end()) continue;
		seen.push_back(id);
		names += (names.empty() ? "" : " & ") + NameIn(s, id);
	}
	return names;
}

} // namespace

const char* const kDefenderFix =
    "Windows Defender (or another antivirus) can block sfxt-bridge.exe: open Windows Security > Virus & threat protection > "
    "Protection history, restore the blocked Ember file, then add an exclusion for Ember's folder.";

const char* StageWord(Stage stage) {
	switch (stage) {
	case Stage::JoiningLobby: return "joining lobby";
	case Stage::InLobby: return "in lobby";
	case Stage::InSelect: return "in select";
	case Stage::Fighting: return "fighting";
	case Stage::Watching: return "watching";
	case Stage::Result: return "result";
	}
	return "";
}

Tone StageTone(Stage stage) {
	switch (stage) {
	case Stage::JoiningLobby:
	case Stage::InSelect: return Tone::Pending;
	case Stage::Fighting:
	case Stage::Watching: return Tone::Success;
	case Stage::InLobby:
	case Stage::Result: return Tone::Neutral;
	}
	return Tone::Neutral;
}

const char* FormTeamWord(FormTeam progress) {
	switch (progress) {
	case FormTeam::None: return "";
	case FormTeam::Asked: return "Form Team asked";
	case FormTeam::Answered: return "Form Team answered";
	case FormTeam::Formed: return "Team formed";
	}
	return "";
}

std::optional<Stage> StageOf(const room::State& s, const room::Member& m, const StageFacts& facts) {
	if (!m.compatible) return std::nullopt;
	const bool here = InLobby(facts, m.id);
	if (s.phase == room::Phase::Playing && s.match) {
		if (s.match->Fights(m.id)) return here ? Stage::InLobby : facts.battleLive ? Stage::Fighting : Stage::InSelect;
		if (s.match->Watches(m.id)) return Stage::Watching;
		return here ? Stage::InLobby : Stage::JoiningLobby;
	}
	if (here) return Stage::InLobby;
	if (s.last && s.last->match == s.matches) return Stage::Result;
	return Stage::JoiningLobby;
}

std::vector<Banner> BannersOf(const room::State* s, int self, const native::Inputs& in, const StageFacts& facts) {
	std::vector<Banner> out;
	if (!facts.closed.empty()) out.push_back({BlockerKind::Closed, "The room is over: " + facts.closed + ".", Tone::Error});
	if (in.blocked == firststart::kNoSave) out.push_back({BlockerKind::NoSave, in.blocked, Tone::Pending});
	else if (!in.dataUpdate.empty() && in.blocked == native::DataBlock(in.dataUpdate)) out.push_back({BlockerKind::GameData, in.blocked, Tone::Error});
	else if (!in.blocked.empty()) out.push_back({BlockerKind::Expired, in.blocked, Tone::Error});
	if (!in.warning.empty()) out.push_back({BlockerKind::Warning, in.warning, Tone::Pending});
	if (s)
		for (const room::Member& m : s->members)
			if (!m.compatible)
				out.push_back({BlockerKind::Fingerprint,
				               m.id == self ? "Your game data differs from the host's, so you can neither play nor watch: " +
				                                  native::DataAdvice(in.dataTarget, in.dataUpdate) + "."
				                            : m.name + " is on different game data: they can neither play nor watch until their game matches the "
				                                       "host's (everyone needs " +
				                                  (in.dataTarget.empty() ? std::string("the same game data") : in.dataTarget) + " and the same Ember).",
				               Tone::Error});
	const bool bridgeFailed = in.netFault == NetFault::NoBridge || in.netFault == NetFault::OldBridge || in.netFault == NetFault::BridgePortBusy ||
	                          in.netFault == NetFault::BridgeStopped;
	const bool reached = s && (self != room::kHostId || s->members.size() > 1);
	if (!in.seated && in.members.empty() && (reached || bridgeFailed)) {
		std::string text = "The connection to the room is gone: Ember's bridge stopped.";
		if (in.netFault == NetFault::NoBridge) text += std::string(" ") + kDefenderFix;
		else if (in.netFault == NetFault::OldBridge) text += " This Ember's bridge is too old for rooms: install the same SFxT Ember on every machine.";
		else if (in.netFault == NetFault::BridgePortBusy) text += " Ember's netplay bridge could not take its port (something else is using it). Close the other copy or wait a moment, then try again.";
		out.push_back({BlockerKind::BridgeGone, text, Tone::Error});
	}
	if (s && s->phase == room::Phase::Playing && s->match && s->match->Fights(self) && !facts.battleLive)
		out.push_back({BlockerKind::Handoff, !facts.progress.empty() ? facts.progress : "Entering the game's online lobby\xE2\x80\xA6", Tone::Neutral});
	if (!facts.problem.empty()) out.push_back({BlockerKind::Problem, facts.problem, Tone::Error});
	return out;
}

Board BuildBoard(const room::State& s, int self, const ui::NativeRoomView& nv, const native::Inputs& in, const StageFacts& facts) {
	Board b;
	b.code = nv.code;
	b.codeNote = nv.codeNote;
	b.isHost = self == room::kHostId;
	b.listed = s.listed;
	b.hub = nv.hub;
	b.canLeave = nv.canLeave;
	b.rules = s.rules;
	b.phase = s.phase;
	const bool playing = s.phase == room::Phase::Playing && s.match;
	for (const room::Member& m : s.members) {
		MemberRow row;
		row.id = m.id;
		row.name = m.name;
		row.self = m.id == self;
		row.host = m.id == room::kHostId;
		row.ready = m.ready;
		row.compatible = m.compatible;
		row.role = m.role;
		row.delay = m.delay;
		if (const ui::NativeMember* link = NativeAt(nv, m.id)) {
			row.ping = link->ping;
			row.rttMs = link->rttMs;
		}
		row.stage = StageOf(s, m, facts);
		row.seat = s.SeatOf(m.id);
		row.place = s.PlaceOf(m.id);
		b.members.push_back(std::move(row));
	}
	for (std::size_t i = 0; i < s.table.line.size(); ++i)
		b.line.push_back({s.table.line[i], NameIn(s, s.table.line[i]), static_cast<int>(i)});
	if (s.rules.mode == room::Mode::Pairs)
		for (int side = 0; side < 2; ++side) {
			b.teams[side].members = {s.table.seats[side], s.table.seats[side + 2]};
			b.teams[side].progress = facts.formTeam;
		}
	if (playing) {
		b.strip.running = true;
		b.strip.id = s.match->id;
		b.strip.side1 = SideNames(s, *s.match, 0);
		b.strip.side2 = SideNames(s, *s.match, 1);
		b.strip.score = s.table.score;
		b.strip.watchingHere = s.match->Watches(self);
	}
	b.banners = BannersOf(&s, self, in, facts);
	if (const room::Member* me = s.Find(self)) {
		b.selfIn = true;
		b.selfReady = me->ready;
		b.selfCompatible = me->compatible;
		b.selfDelay = me->delay;
		b.selfRole = me->role;
		b.selfSeat = s.SeatOf(self);
		b.selfFights = playing && s.match->Fights(self);
		const int place = s.PlaceOf(self);
		if (b.selfSeat < 0 && place >= 0) b.selfPlaceLine = PlaceText(place);
	}
	b.startBlocker = room::StartBlocker(s);
	return b;
}

Board PresenceBoard(const ui::NativeRoomView& nv, const native::Inputs& in, const StageFacts& facts) {
	Board b;
	b.code = nv.code;
	b.codeNote = nv.codeNote;
	b.isHost = nv.isHost;
	b.hub = nv.hub;
	b.canLeave = nv.canLeave;
	for (const ui::NativeMember& m : nv.members) {
		if (!m.up) continue;
		MemberRow row;
		row.id = m.seat;
		row.name = m.name;
		row.self = m.self;
		row.host = m.host;
		row.ping = m.ping;
		row.rttMs = m.rttMs;
		b.members.push_back(std::move(row));
	}
	b.banners = BannersOf(nullptr, room::kNoMember, in, facts);
	return b;
}

std::string PlaceText(int place) {
	if (place <= 0) return "You play next";
	const int n = place + 1;
	const char* suffix = n % 100 >= 11 && n % 100 <= 13 ? "th" : n % 10 == 1 ? "st" : n % 10 == 2 ? "nd" : n % 10 == 3 ? "rd" : "th";
	return "You are " + std::to_string(n) + suffix + " in line";
}

std::string DelayWord(int delay) { return delay <= 0 ? "Auto" : std::to_string(delay) + " f"; }

std::string ModeWord(room::Mode mode) { return mode == room::Mode::Pairs ? "2v2 teams" : "1v1 with a line"; }

std::string RotationWord(room::Rotation rotation) {
	switch (rotation) {
	case room::Rotation::WinnerStays: return "Winner stays";
	case room::Rotation::LoserStays: return "Loser stays";
	case room::Rotation::BothRotate: return "Both rotate";
	}
	return "";
}

std::string TimerWord(int timer) { return timer == 0 ? "No limit" : std::to_string(timer); }

std::vector<RoomCard> BuildRoomCards(const std::vector<ui::ListedRoom>& rooms, const std::string& version, const std::string& dataAdvice) {
	// A room version is "<protocol>-<data hash>" (Room.cxx Version): the same protocol with another hash is the same
	// room code on other game data (B169), which no Ember update fixes.
	const auto protocol = [](const std::string& v) { return v.substr(0, v.find('-')); };
	std::vector<RoomCard> out;
	for (const ui::ListedRoom& r : rooms) {
		RoomCard card;
		card.code = r.code;
		card.name = r.name;
		card.version = r.version;
		card.players = (std::max)(r.players, 0);
		card.capacity = (std::max)(r.capacity, 1);
		card.full = card.players >= card.capacity;
		card.joinable = r.version == version;
		const bool otherData = r.version.find('-') != std::string::npos && protocol(r.version) == protocol(version);
		if (!card.joinable)
			card.lockNote = otherData ? dataAdvice + "."
			                          : "The host runs room version " + r.version + ", this game " + version + ": update both to the same SFxT Ember.";
		out.push_back(std::move(card));
	}
	return out;
}

std::string EntryBlocker(const native::Inputs& in) { return in.blocked; }

JoinLine JoinStatus(const native::Inputs& in, const std::string& closedWhy) {
	switch (in.netFault) {
	case NetFault::NoBridge: return {std::string("Ember's bridge did not start (sfxt-bridge.exe not found). ") + kDefenderFix, Tone::Error};
	case NetFault::OldBridge: return {"This Ember's bridge is too old for rooms: install the same SFxT Ember on both machines.", Tone::Error};
	case NetFault::BridgePortBusy: return {"Ember's netplay bridge could not take its port (something else is using it). Close any other Ember/SFxT window and try again.", Tone::Error};
	case NetFault::UnknownCode:
	case NetFault::NotACode: return {"No room has that code: check it with the host (a code ends when its room closes).", Tone::Error};
	// The service's own words, as the sidecar has them (anything said after them included).
	case NetFault::CodeBusy:
	case NetFault::CodeUnreachable: return {Capitalised(in.netStatus) + ".", Tone::Error};
	case NetFault::HostUnreachable: return {Capitalised(native::NetFaultWords(NetFault::HostUnreachable)) + ".", Tone::Error};
	case NetFault::BridgeStopped:
		return {"Ember's netplay bridge stopped before it reached the room (sfxt.log has its lines). Try again.", Tone::Error};
	case NetFault::None: break;
	}
	if (!closedWhy.empty()) return {Capitalised(closedWhy) + ".", Tone::Error};
	return {in.netStatus, Tone::Neutral};
}

} // namespace sfxt::shell
