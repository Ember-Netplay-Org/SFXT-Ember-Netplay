// The room screen's view of the room, and its actions carried out (RoomPresenter.hxx).
#include "RoomPresenter.hxx"

namespace sfxt::room {
namespace {

const char* const Dot = " \xC2\xB7 ";

struct Ping {
	ui::PingBand band = ui::PingBand::None;
	int rttMs = -1;
};

// A member's round trip as the bridge has it, and its band; none for this machine's own.
Ping PingOf(const Client& client, int id, bool self) {
	const Peer* peer = self ? nullptr : client.PeerAt(id);
	const int rttMs = peer ? peer->rttMs : -1;
	return {PingBandOf(rttMs, self), rttMs};
}

std::string NameOf(const State& s, int id) {
	const Member* m = s.Find(id);
	return m ? m->name : "?";
}

// "A vs B", or "A & C vs B & D" in 2v2.
std::string Versus(const State& s, const std::array<int, kSeats>& seats) {
	std::string sides[2];
	for (int seat = 0; seat < SeatsIn(s.rules.mode); ++seat) {
		std::string& side = sides[SideOfSeat(seat)];
		side += (side.empty() ? "" : " & ") + NameOf(s, seats[seat]);
	}
	return sides[0] + " vs " + sides[1];
}


std::string ResultText(const State& s) {
	if (!s.last) return {};
	const std::string head = "Match " + std::to_string(s.last->match) + ": ";
	std::string winners;
	for (const int id : s.last->winners)
		if (const Member* m = s.Find(id)) winners += (winners.empty() ? "" : " & ") + m->name;
	switch (s.last->outcome) {
	case Outcome::Side1:
	case Outcome::Side2: return head + (winners.empty() ? std::string("side ") + (s.last->outcome == Outcome::Side1 ? "1" : "2") : winners) + " won";
	case Outcome::Draw: return head + "a draw";
	case Outcome::Abandoned: return head + "abandoned, a fighter left";
	case Outcome::Failed: return head + "could not start: " + s.last->why;
	}
	return {};
}

// Where a member is, as the members panel says it.
std::string WhereOf(const State& s, const Member& m) {
	if (!m.compatible) return "Different game data";
	const int seat = s.SeatOf(m.id);
	if (seat >= 0) return "P" + std::to_string(seat + 1) + (s.phase == Phase::Playing ? std::string(Dot) + "Playing" : m.ready ? std::string(Dot) + "Ready" : "");
	const int place = s.PlaceOf(m.id);
	const bool watches = s.match && s.match->Watches(m.id);
	if (place >= 0) return "Line #" + std::to_string(place + 1) + (s.match && !watches ? std::string(Dot) + "watches next" : "");
	return s.match && !watches ? "Watches next" : "Watching";
}

std::string StatusOf(const State& s, const Member& me, bool host) {
	if (!me.compatible) return "Your game data differs from the host's: you cannot play or watch in this room.";
	if (s.match) {
		const std::string vs = Versus(s, s.table.seats);
		if (s.match->Fights(me.id)) return "Your match is on.";
		if (s.match->Watches(me.id)) return "Watching " + vs + ".";
		return vs + " is on: you watch the next one.";
	}
	const int seat = s.SeatOf(me.id), place = s.PlaceOf(me.id);
	if (seat >= 0) {
		switch (StartBlocker(s)) {
		case Refusal::SeatsOpen: return host ? "Waiting for players: share the code." : "Waiting for players.";
		case Refusal::SameFighter: return "A team has one fighter twice: pick another.";
		case Refusal::NotReady:
			if (!me.ready) return "Pick your team, then Ready.";
			for (int i = 0; i < SeatsIn(s.rules.mode); ++i)
				if (const Member* other = s.Find(s.table.seats[i]); other && !other->ready) return "Waiting for " + other->name + " to get ready.";
			break;
		default: break;
		}
		return host ? "Everyone is ready: start the match." : "Everyone is ready: the host starts the match.";
	}
	if (place == 0) return "You're next in line.";
	if (place > 0) return "You're #" + std::to_string(place + 1) + " in line.";
	return "You watch the matches.";
}

} // namespace

ui::PingBand PingBandOf(int rttMs, bool self) {
	if (self) return ui::PingBand::None;
	if (rttMs < 0 || rttMs == kRttUnknown) return ui::PingBand::Measuring;
	return rttMs < 80 ? ui::PingBand::Good : rttMs < 150 ? ui::PingBand::Fair : ui::PingBand::Poor;
}

ui::TableView Present(const Client* client, const Around& around) {
	ui::TableView v;
	v.canOpen = around.blocked.empty();
	v.code = around.code;
	v.codeNote = around.codeNote;
	v.rooms = around.rooms;
	v.listing = around.listing;
	v.version = around.version;
	const std::string closed = client && !client->Closed().empty() ? client->Closed() : around.closed;
	if (!client || !client->Closed().empty()) {
		v.stage = around.opening ? ui::TableStage::Joining : ui::TableStage::Home;
		v.alert = !around.blocked.empty() || !closed.empty();
		v.status = !around.blocked.empty() ? around.blocked
		           : !closed.empty()       ? "The room closed: " + closed + "."
		           : around.opening        ? "Opening the room (" + around.netStatus + ")"
		                                   : "Host a room, join one by its code, or pick one from the public list.";
		return v;
	}
	v.isHost = client->IsHost();
	const int self = client->Self();
	const State* s = client->Room();
	if (!s) {
		v.stage = ui::TableStage::Joining;
		v.alert = client->HostSilent();
		v.status = v.alert ? "No answer from the host's room: its Ember may be older; update both."
		                   : "Joining the room (" + around.netStatus + ")";
		return v;
	}
	v.stage = s->phase == Phase::Playing ? ui::TableStage::Playing : ui::TableStage::Lobby;
	v.rules = s->rules;
	v.isPublic = s->listed;
	v.score = s->table.score;
	v.result = ResultText(*s);
	const auto ping = [&](ui::RoomMember& row) {
		const Ping p = PingOf(*client, row.id, row.self);
		row.ping = p.band;
		row.rttMs = p.rttMs;
	};
	for (int seat = 0; seat < kSeats; ++seat) {
		ui::TableSeat& t = v.seats[seat];
		t.open = seat < SeatsIn(s->rules.mode);
		const Member* m = s->Find(s->table.seats[seat]);
		if (!t.open || !m) continue;
		t.member = m->id;
		t.name = m->name;
		t.self = m->id == self;
		t.ready = m->ready;
		t.pick = m->pick;
		if (m->streak > 1) t.note = std::to_string(m->streak) + " wins in a row";
		else if (m->streak == 1) t.note = "1 win";
		const Ping p = PingOf(*client, m->id, t.self);
		t.ping = p.band;
		t.rttMs = p.rttMs;
	}
	for (const Member& m : s->members) {
		ui::RoomMember row;
		row.id = m.id;
		row.name = m.name;
		row.self = m.id == self;
		row.host = m.id == kHostId;
		row.where = WhereOf(*s, m);
		row.alert = !m.compatible;
		ping(row);
		v.members.push_back(row);
		if (s->PlaceOf(m.id) >= 0) continue;
		if (m.compatible && s->SeatOf(m.id) < 0) v.watching.push_back(m.name);
	}
	for (const int id : s->table.line) v.line.push_back(NameOf(*s, id));
	// The bridge's members the room does not have: on their way in, or refused for another version.
	for (const Peer& p : client->Peers()) {
		if (!p.up || s->Find(p.seat)) continue;
		ui::RoomMember row;
		row.id = p.seat;
		row.name = CleanName(p.name, p.seat);
		row.self = p.seat == self;
		row.where = client->Refused(p.seat) ? "Other Ember version" : "Joining";
		row.alert = client->Refused(p.seat);
		ping(row);
		v.members.push_back(row);
	}
	const Member* me = s->Find(self);
	if (!me) {
		v.status = "Joining the room (" + around.netStatus + ")";
		return v;
	}
	const bool fighting = s->match && s->match->Fights(me->id);
	v.seat = s->SeatOf(me->id);
	v.role = me->role;
	v.ready = me->ready;
	v.delay = me->delay;
	v.pick = me->pick;
	v.canPick = v.canRole = me->compatible && !fighting;
	v.canReady = v.canPick && v.seat >= 0;
	v.canStart = v.isHost && StartBlocker(*s) == Refusal::None;
	v.alert = !me->compatible || StartBlocker(*s) == Refusal::SameFighter;
	v.status = StatusOf(*s, *me, v.isHost);
	if (!around.warning.empty() && !v.alert) v.status += " " + around.warning;
	return v;
}

Effect Carry(Client* client, const ui::TableAction& a, const Around& around, std::uint32_t random) {
	using K = ui::TableAction::Kind;
	switch (a.kind) {
	case K::Host: return {around.blocked.empty() && !client ? Effect::Kind::Host : Effect::Kind::None, {}};
	case K::Join: return {around.blocked.empty() && !client && !a.text.empty() ? Effect::Kind::Join : Effect::Kind::None, a.text};
	case K::Browse: return {Effect::Kind::List, {}};
	case K::Leave: return {Effect::Kind::Leave, {}};
	case K::Close: return {Effect::Kind::Close, {}};
	case K::SetPublic:
		if (!client || !client->IsHost()) return {};
		client->SetListed(a.on);
		return {Effect::Kind::Publish, a.on ? around.version + " " + around.name : std::string()};
	case K::SetPick: if (client) client->SetPick(a.pick); break;
	case K::Ready: if (client) client->SetReady(a.on, a.delay); break;
	case K::SetRole: if (client) client->SetRole(a.role); break;
	case K::SetRules: if (client) client->SetRules(a.rules); break;
	case K::Start: if (client) client->Start(random); break;
	}
	return {};
}

} // namespace sfxt::room
