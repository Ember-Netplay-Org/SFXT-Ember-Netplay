#include "EmberOnline.hxx"
#include "EmberSettings.hxx"

#include <common/InputDelay.hxx>
#include <ui/MenuNavigation.hxx>

#include <algorithm>
#include <cstring>
#include <utility>

namespace sfxt::ember {
namespace E = sf4e::room;
namespace net = sf4e::netplay;
using sf4e::ui::ShellAction;

namespace {

constexpr E::MemberId IdOf(int member) { return member < 0 ? 0 : static_cast<E::MemberId>(member + 1); }
// Ember's round times (common/RoomRules.hxx RoundTimes) end in 9999, its "no time limit"; SFxT's timer 0 is that.
constexpr std::uint16_t kNoTimeLimit = 9999;

std::string NameOf(const EmberNetMember& m) {
	const std::string name(m.name, strnlen(m.name, sizeof m.name));
	return name.empty() ? "Player" : name;
}

// Until the game's own select hands the room the picks (the netcode side's, BUILD_PLAN I12), each seat shows a team
// of its own, so a 2v2 side never has one fighter twice (StartBlocker SameFighter).
room::Pick SeatPick(int seat) {
	static const char* const teams[room::kMaxMembers][2] = {{"RYU", "KEN"}, {"KAZ", "JIN"}, {"GKI", "JRI"}, {"NIN", "KIN"}, {"CDY", "GUY"}, {"BOB", "YOS"}};
	const auto& t = teams[(std::max)(0, seat) % room::kMaxMembers];
	return {{t[0], 0, 0}, {t[1], 0, 0}};
}

bool Offered(const int (&values)[3], int value) { return std::find(std::begin(values), std::end(values), value) != std::end(values); }
bool Offered(const int (&values)[4], int value) { return std::find(std::begin(values), std::end(values), value) != std::end(values); }

// A room this machine creates: the table's rules, and whose delay its fighters play at as Create's defaults say
// (PlayerPreferences::roomDelayPolicy, Own unless the player chose Shared), so each player's delay row counts.
room::Rules HostRules(const E::Rules& table, const room::Rules& current, E::DelayPolicy policy) {
	room::Rules r = RoomRules(table, current);
	r.delay = DelayPolicyOf(policy);
	return r;
}

} // namespace

room::DelayPolicy DelayPolicyOf(E::DelayPolicy policy) { return policy == E::DelayPolicy::Shared ? room::DelayPolicy::Shared : room::DelayPolicy::Own; }

E::Rules TableRules(const room::Rules& rules) {
	E::Rules t;
	t.format = static_cast<E::SetFormat>(std::clamp(rules.firstTo, 1, room::kMaxFirstTo));
	t.rotation = static_cast<E::RotationMode>(rules.rotation);
	t.roundCount = static_cast<std::uint8_t>(rules.rounds);
	t.roundTime = rules.timer == 0 ? kNoTimeLimit : static_cast<std::uint16_t>(rules.timer);
	t.teams = rules.mode == room::Mode::Pairs;
	// The game's own select screen has no editions, and its result screen its own rematch.
	t.editionSelect = false;
	t.instantRematch = false;
	return t;
}

room::Rules RoomRules(const E::Rules& table, const room::Rules& current) {
	room::Rules r = current;
	// SFxT's room always rotates after a set: "no set length" keeps the set it had.
	if (table.format != E::SetFormat::Unlimited) r.firstTo = static_cast<int>(table.format);
	r.rotation = static_cast<room::Rotation>(table.rotation);
	if (Offered(room::kRoundCounts, table.roundCount)) r.rounds = table.roundCount;
	const int timer = table.roundTime == kNoTimeLimit ? 0 : table.roundTime;
	if (Offered(room::kTimers, timer)) r.timer = timer;
	r.mode = table.teams ? room::Mode::Pairs : room::Mode::Singles;
	return r.Valid() ? r : current;
}

E::Snapshot SnapshotOf(const room::State& s, int self) {
	E::Snapshot snap;
	snap.revision = s.revision;
	snap.capacity = static_cast<std::uint8_t>(room::kMaxMembers);
	snap.tableCount = 1;
	snap.host = IdOf(room::kHostId);
	snap.localMember = IdOf(self);
	snap.delayPolicy = s.rules.delay == room::DelayPolicy::Own ? E::DelayPolicy::Own : E::DelayPolicy::Shared;
	if (const room::Member* host = s.Find(room::kHostId)) snap.name = host->name + "'s room";

	E::Table& t = snap.tables[0];
	t.id = 0;
	t.revision = s.revision;
	t.rules = TableRules(s.rules);
	t.matchGeneration = s.matches;
	const auto& seats = s.table.seats;
	const int open = room::SeatsIn(s.rules.mode);
	t.p1 = IdOf(seats[0]);
	t.p2 = IdOf(seats[1]);
	if (s.rules.mode == room::Mode::Pairs) t.partners = {IdOf(seats[2]), IdOf(seats[3])};
	for (int member : s.table.line) t.queue.push_back(IdOf(member));
	t.score[0] = static_cast<std::uint32_t>(s.table.score[0]);
	t.score[1] = static_cast<std::uint32_t>(s.table.score[1]);

	const bool playing = s.phase == room::Phase::Playing && s.match;
	bool full = true;
	for (int side = 0; side < 2; ++side) {
		bool sideReady = true, anyone = false;
		for (int seat = side; seat < open; seat += 2) {
			const room::Member* m = seats[seat] == room::kNoMember ? nullptr : s.Find(seats[seat]);
			if (!m) { full = false; sideReady = false; continue; }
			anyone = true;
			sideReady = sideReady && m->ready;
			if (seat == side) t.inputDelay[side] = static_cast<std::uint8_t>(m->delay);
		}
		t.ready[side] = anyone && sideReady;
	}
	t.phase = playing ? E::TablePhase::Playing : !full ? E::TablePhase::Idle : t.ready[0] && t.ready[1] ? E::TablePhase::Ready
	                                                                                                    : E::TablePhase::Waiting;
	for (std::size_t i = 0; i < s.members.size(); ++i) {
		const room::Member& m = s.members[i];
		E::Member e;
		e.id = IdOf(m.id);
		e.name = m.name;
		e.host = m.id == room::kHostId;
		e.joinOrder = i + 1;
		e.selectedDelay = e.frozenDelay = static_cast<std::uint8_t>(m.delay);
		e.setsWon = static_cast<std::uint16_t>(m.wins);
		e.setsLost = static_cast<std::uint16_t>(m.losses);
		const int seat = s.SeatOf(m.id);
		if (seat >= 0) {
			e.table = 0;
			e.seat = static_cast<std::int8_t>(room::SideOfSeat(seat));
			e.status = playing && s.match->Fights(m.id) ? E::MemberStatus::Playing : m.ready ? E::MemberStatus::Ready : E::MemberStatus::Seated;
			if (m.streak > 0 && m.streak > static_cast<int>(t.streak)) { t.streakHolder = e.id; t.streak = static_cast<std::uint32_t>(m.streak); }
		} else if (s.PlaceOf(m.id) >= 0) {
			e.status = E::MemberStatus::Queued;
		} else if (m.compatible && m.role == room::Role::Watch) {
			e.status = E::MemberStatus::Watching;
			t.spectators.push_back(e.id);
		}
		snap.members.push_back(std::move(e));
	}
	// While a match runs, everyone not fighting watches it (a GGPO spectator), the line included.
	if (playing)
		for (int member : s.match->spectators)
			if (std::find(t.spectators.begin(), t.spectators.end(), IdOf(member)) == t.spectators.end()) t.spectators.push_back(IdOf(member));
	return snap;
}

E::Snapshot PresenceOf(const native::Inputs& in, int hostSeat) {
	E::Snapshot snap;
	snap.capacity = static_cast<std::uint8_t>(room::kMaxMembers);
	snap.tableCount = 1;
	snap.host = IdOf(hostSeat);
	snap.localMember = in.seated ? IdOf(in.self.seat) : 0;
	snap.tables[0].id = 0;
	std::vector<EmberNetMember> members = in.members;
	if (in.seated && std::none_of(members.begin(), members.end(), [&](const EmberNetMember& m) { return m.seat == in.self.seat; }))
		members.push_back(in.self);
	std::stable_sort(members.begin(), members.end(), [](const EmberNetMember& a, const EmberNetMember& b) { return a.seat < b.seat; });
	for (const EmberNetMember& m : members) {
		if (m.seat < 0 || m.seat >= room::kMaxMembers || (!m.up && m.seat != in.self.seat)) continue;
		if (!snap.members.empty() && snap.members.back().id == IdOf(m.seat)) continue;
		E::Member e;
		e.id = IdOf(m.seat);
		e.name = NameOf(m);
		e.host = m.seat == hostSeat;
		e.joinOrder = snap.members.size() + 1;
		snap.members.push_back(std::move(e));
		if (m.seat == hostSeat) snap.name = NameOf(m) + "'s room";
	}
	return snap;
}

std::vector<net::publicrooms::Room> PublicRoomsOf(const std::vector<ui::ListedRoom>& rooms, const std::string& version) {
	std::vector<net::publicrooms::Room> out;
	for (const ui::ListedRoom& r : rooms) {
		net::publicrooms::Room p;
		p.id = r.code;
		p.name = r.name + "'s room";
		p.hostName = r.name;
		p.members = static_cast<unsigned>((std::max)(r.players, 0));
		p.capacity = static_cast<unsigned>((std::max)(r.capacity, 1));
		p.locked = r.version != version;
		p.type = E::ClassicRoom;
		out.push_back(std::move(p));
		if (out.size() == net::publicrooms::MaxRooms) break;
	}
	return out;
}

const std::vector<std::string>& HiddenRows() {
	static const std::vector<std::string> rows = {
		// Home: Online play and Settings only.
		"selection", "profile", "offline", "training", "replays", "news", "notifications", "awards", "home-matches",
		// Online play: Create, Join and Public rooms; no Ember ID, rankings or Ember relay.
		"identity", "rankings", "relay", "network",
		// Create: what SFxT's room plays. Its name is its host's; it holds six (D9).
		"template", "delete-template", "room-name", "capacity", "room-type", "practice-room", "tables", "wired-only", "delay-policy",
		// A table's rules: the game's select has no editions and its result screen its own rematch; no table names.
		"edition", "instant-rematch", "winner-keeps-fighter", "table-name",
		// The room board: the game's own select picks the team, no Training from the room, one code to copy, no chat
		// and no kicks in SFxT's room yet.
		"room-ultra", "ultra", "appearance", "fighter-options", "stage", "room-training", "copy-short", "room-chat", "room-show-chat", "room-hide-chat", "kick", "transfer-host",
		"room-wired-only",
		// The delay row stays (the player's choice, SETTINGS); SFxT's room runs no connection check to recommend one.
		"check-connection",
		// BETA5: the controller rows. SFxT's game reads its pads and keeps its own button config (its Options), and this
		// port carries none of these rows' requests (Online::Carry drops padAction and inputAction, and no pad is in the
		// view), so a binding set there was never applied or saved. The button prompts row stays: it is saved. (Not "controls":
		// that id is also Settings' Player panel.)
		"controllers", "capture", "keyboard", "game-buttons",
		// SF4 Ember's game options on the Player panel that SFxT's sidecar never reads, so a change there did nothing: its
		// lag edits are USF4 code edits, borderless and background play are its window, and the game reads its own pads.
		// Faster display stays: the sidecar reads it at the game's start (Instance.hxx DisableRenderingThread).
		"background-play", "lower-input-lag", "lower-keyboard-lag", "borderless", "game-reads-pads",
	};
	return rows;
}

net::PlayerPreferences Ported(net::PlayerPreferences p) {
	// No chat in SFxT's room yet, and no first-run welcome (the game has its own first start).
	p.roomShowChat = false;
	p.welcomed = true;
	// A room holds six (D9).
	p.roomCapacity = room::kMaxMembers;
	return p;
}

int MatchDelay(const room::Match& match, int member) {
	const auto mine = std::find_if(match.machines.begin(), match.machines.end(), [&](const room::Machine& m) { return m.member == member; });
	if (mine == match.machines.end()) return 0;
	switch (match.rules.delay) {
	case room::DelayPolicy::Auto: return 0;
	case room::DelayPolicy::Own: return mine->delay;
	case room::DelayPolicy::Shared: {
		int highest = 0;
		for (const room::Machine& m : match.machines) highest = (std::max)(highest, m.delay);
		return highest;
	}
	}
	return 0;
}

Online::Online(native::Origin boot, std::string bootCode) : lifecycle_(boot, std::move(bootCode)) {
	auto& v = view_;
	v.controllerReady = v.canChangeController = v.helperReady = true;
	v.canEditSelection = v.canChangeUltra = false;
	// No SF4 fighter on this machine's seat: SFxT's teams are picked in the game's own select.
	v.selectedPick.fighter = v.selectedPick.ultra = -1;
	v.controller = "Game pad";
	v.network = net::NetworkAvailability::Ready;
	v.hiddenRows = HiddenRows();
	v.tableTeams = true;
	v.build = "SFxT Ember";
	// The bridge stands in for Ember's trusted service: Public rooms need one, and no Ember ID.
	auto& id = v.identity;
	id.known = true;
	id.state = "ready";
	id.emberId = "sfxt";
	id.bridges = {{kService, "", "SFxT Ember", true, true}};
	v.netReport.reported = v.netReport.relayConnected = v.netReport.udp = true;
	// The bridge goes by Iroh's relays, not Ember's regions: "other" is the one code Ember's chip names (an unknown code
	// reads "Relay · not connected", which Beta 1 players took for a real failure).
	v.netReport.relay = "other";
	preferences_.displayName = "Player";
	// SFxT's portraits are not Ember's: the seats show none, and the room opens on its tables and members.
	preferences_.roomCharacterPictures = false;
	preferences_ = Ported(preferences_);
	// Its sets rotate (SFxT's room always rotates after a set).
	preferences_.tableRules.format = E::SetFormat::Ft1;
	if (boot == native::Origin::Host || boot == native::Origin::Join || boot == native::Origin::Hub) opened_ = true;
}

void Online::Open(native::Origin origin, const native::Inputs& in) {
	const std::string name = SelfName(in);
	if (origin == native::Origin::Host) client_.emplace(room::Client::Host(name, in.version));
	else client_.emplace(room::Client::Guest(name, in.version));
	// SFXT_ROOM_MODE (the e2e harness's 2v2 room): the host's table plays that mode from the start.
	if (origin == native::Origin::Host && hostMode_ != room::Mode::Singles)
		if (const room::State* s = client_->Room()) {
			room::Rules rules = s->rules;
			rules.mode = hostMode_;
			client_->SetRules(rules);
		}
	upSince_.fill(0);
	hostSince_ = 0;
	settled_ = false;
	lobbyWaitSince_ = 0;
	lobbyWaitTold_ = false;
	lobbyWaiting_.clear();
	lobbyProblem_.clear();
	refusalTold_.fill(false);
	++rooms_;
	closed_.clear();
	picked_ = false;
}

void Online::Pump(std::uint32_t nowMs, const native::Inputs& in) {
	now_ = nowMs;
	// A room opened at boot (SFXT_ROOM): its side of the room as soon as the version is known.
	// The hub (SFXT_ROOM=hub) has no room host of its own: its seat 0 hosts the room (as FLOW's lobby, I1), once seated.
	if (opened_ && !client_ && !in.version.empty()) {
		const auto phase = lifecycle_.View(in);
		if (phase.isHost) Open(native::Origin::Host, in);
		else if (!phase.hub) Open(native::Origin::Join, in);
		else if (in.seated) Open(in.self.seat == room::kHostId ? native::Origin::Host : native::Origin::Join, in);
		if (!phase.hub || in.seated) opened_ = false;
	}
	// B165: the code this PC hosts, kept (and saved) so a later Join of it warns.
	if (lifecycle_.Hosting() && !in.ticket.empty() && lifecycle_.NoteHosted(in.ticket)) Changed();
	// B165: the join under way ends seated, or with a fault: a dead code (nobody answered, no such code) is forgotten,
	// and any failed join leaves the room itself (TakeFailedJoin), or it stayed open behind the Join screen's Back.
	if (!joining_.empty()) {
		using F = native::NetFault;
		if (in.seated) JoinEnded(false);
		else if (in.netFault != F::None) {
			JoinEnded(in.netFault == F::HostUnreachable || in.netFault == F::UnknownCode || in.netFault == F::NotACode);
			lifecycle_.Apply({ui::NativeAction::Kind::Leave}, in);
			client_.reset();
			failedJoin_ = true;
		}
	}
	if (!client_) return;
	std::vector<room::Peer> peers;
	for (const EmberNetMember& m : in.members) peers.push_back({m.seat, m.gen, m.up != 0, m.rttMs, NameOf(m)});
	client_->OnMembers(nowMs, in.seated ? in.self.seat : -1, peers);
	if (const room::State* s = client_->Room()) NoteRefusals(*s);
	if (const room::State* s = client_->Room(); !picked_ && s && s->Find(client_->Self())) {
		client_->SetPick(SeatPick(client_->Self()));
		picked_ = true;
	}
	// Unattended (SetAutoReady): a seated member is Ready again after each match, at most once a second.
	if (const room::State* s = client_->Room(); autoReady_ && s && s->phase == room::Phase::Lobby && s->SeatOf(client_->Self()) >= 0 &&
	    nowMs - readyAskedAt_ >= 1000)
		if (const room::Member* me = s->Find(client_->Self()); me && me->compatible && !me->ready) {
			readyAskedAt_ = nowMs;
			client_->SetReady(true, me->delay);
		}
	// 2V2: the host starts once every member up on the bridge is in the room, or kHelloWaitMs after it came up (an Ember
	// without the room lines never says hello). A match started before then would leave a member that is still
	// joining out of its spectators, which I12 freezes at the start (the e2e rooms of four started their first match as
	// "2 machines, 0 watching" while two members were still saying hello).
	bool arriving = false;
	if (const room::State* s = client_->Room(); s && client_->IsHost()) {
		std::array<bool, room::kMaxMembers> up{};
		for (const EmberNetMember& m : in.members)
			if (m.up && m.seat >= 0 && m.seat < room::kMaxMembers && !(in.seated && m.seat == in.self.seat)) up[m.seat] = true;
		for (int seat = 0; seat < room::kMaxMembers; ++seat) {
			if (!up[seat]) {
				upSince_[seat] = 0;
				continue;
			}
			if (!upSince_[seat]) upSince_[seat] = nowMs | 1;
			// (nowMs | 1) as the stamp is: an even tick minus its own stamp would wrap to ~4e9 ("no wait" on the first frame).
			if (!s->Find(seat) && (nowMs | 1) - upSince_[seat] < room::kHelloWaitMs) arriving = true;
		}
		// 2V2-FIX: the room's first match waits for the members the room expects (SFXT_ROOM_MEMBERS), not only for the
		// ones already up: the challenger runs started match 1 during boot, before seat 2 had come up on the hub.
		if (!hostSince_) hostSince_ = nowMs | 1;
		if (expected_ > 0 && !settled_ && s->phase == room::Phase::Lobby) {
			std::string missing;
			for (int seat = 0; seat < expected_ && seat < room::kMaxMembers; ++seat)
				if (seat != client_->Self() && (!up[seat] || !s->Find(seat))) missing += (missing.empty() ? "" : ",") + std::to_string(seat);
			const std::uint32_t waited = (nowMs | 1) - hostSince_;
			if (missing.empty()) {
				settled_ = true;
				notes_.push_back("room: settled: the " + std::to_string(expected_) + " members the room expects are in it, after " +
				                 std::to_string(waited / 1000) + " s");
			} else if (waited >= kSettleWaitMs) {
				settled_ = true;
				notes_.push_back("room: not settled after " + std::to_string(kSettleWaitMs / 1000) + " s: starting without seat(s) " + missing +
				                 " (expected " + std::to_string(expected_) + " members, SFXT_ROOM_MEMBERS)");
			} else {
				arriving = true;
			}
		}
	}
	if (const room::State* s = client_->Room(); s && client_->IsHost() && s->phase == room::Phase::Lobby && !arriving &&
	    room::StartBlocker(*s) == room::Refusal::None) {
		if (LobbyReady(*s, nowMs)) client_->Start(nowMs * 2654435761u);
	} else {
		lobbyWaitSince_ = 0;
		lobbyWaitTold_ = false;
		lobbyWaiting_.clear();
		lobbyProblem_.clear();
	}
}

bool Online::LobbyReady(const room::State& s, std::uint32_t nowMs) {
	std::string missing;
	int count = 0;
	if (lobbyGate_)
		for (int seat = 0; seat < room::SeatsIn(s.rules.mode); ++seat) {
			const int member = s.table.seats[seat];
			if (member < 0 || member >= room::kMaxMembers || inLobby_[member]) continue;
			const room::Member* m = s.Find(member);
			missing += (missing.empty() ? "" : ", ") + (m && !m->name.empty() ? m->name : "seat " + std::to_string(member));
			++count;
		}
	if (!count) {
		if (lobbyWaitSince_) notes_.push_back("room: every fighter is in the game's lobby after " + std::to_string(((nowMs | 1) - lobbyWaitSince_) / 1000) + " s: the match starts");
		lobbyWaitSince_ = 0;
		lobbyWaitTold_ = false;
		lobbyWaiting_.clear();
		lobbyProblem_.clear();
		return true;
	}
	if (!lobbyWaitSince_) {
		lobbyWaitSince_ = nowMs | 1;
		notes_.push_back("room: the table is Ready; the match waits for " + missing + " to reach the game's lobby");
	}
	const std::uint32_t waited = (nowMs | 1) - lobbyWaitSince_;
	lobbyWaiting_ = "Waiting for " + missing + " to reach the game's lobby (" + std::to_string(waited / 1000) + " s)";
	if (waited >= kLobbyWaitMs && !lobbyWaitTold_) {
		lobbyWaitTold_ = true;
		const std::string limit = std::to_string(kLobbyWaitMs / 1000) + " s";
		lobbyProblem_ = missing + (count > 1 ? " have" : " has") + " not reached the game's lobby in " + limit +
		                ": their game could not join yours (their screen says why). Still waiting; Leave to give up.";
		notes_.push_back("room: the match still waits: not in the game's lobby after " + limit + ": " + missing);
		problems_.push_back(std::to_string(count) + " fighter(s) not in the game's lobby after " + limit);
	}
	return false;
}

bool Online::OnLine(int from, std::string_view line) { return client_ && client_->OnLine(from, line); }

std::vector<room::Send> Online::TakeSends() { return client_ ? client_->TakeSends() : std::vector<room::Send>{}; }

std::vector<room::Event> Online::TakeEvents() {
	if (!client_) return {};
	std::vector<room::Event> events = client_->TakeEvents();
	for (const room::Event& e : events)
		if (e.kind == room::Event::Kind::Closed) {
			closed_ = e.why;
			// B165: a guest's room closed (the host left, another version): its code is dead, seated or not.
			if (client_->IsHost()) continue;
			JoinEnded(true);
			if (!lastCode_.empty()) {
				lastCode_.clear();
				Changed();
			}
		}
	return events;
}

// B2: a member on other game data, once, in the log, with what this machine knows of it: the host has the fingerprint
// its hello carried; every machine has its own (and its parts). The room board says it to the player.
void Online::NoteRefusals(const room::State& s) {
	std::array<bool, room::kMaxMembers> differs{};
	for (const room::Member& m : s.members)
		if (m.id >= 0 && m.id < room::kMaxMembers && !m.compatible) differs[m.id] = true;
	for (int id = 0; id < room::kMaxMembers; ++id) {
		if (differs[id] && !refusalTold_[id]) {
			const room::Member* m = s.Find(id);
			const bool self = id == client_->Self();
			const std::string theirs = client_->IsHost() ? client_->HelloFingerprint(id) : std::string();
			std::string note = "room: seat " + std::to_string(id) + " (" + (m ? m->name : std::string("?")) + (self ? ", this machine" : "") +
			                   ") refused: different game data: ";
			note += self ? "the host's is not this game's " + client_->Fingerprint()
			             : "theirs " + (theirs.empty() ? std::string("not known here") : theirs) + ", this game's " + client_->Fingerprint();
			if (!fingerprintParts_.empty()) note += " (" + fingerprintParts_ + ")";
			notes_.push_back(std::move(note));
		}
		refusalTold_[id] = differs[id];
	}
}

void Online::JoinEnded(bool dead) {
	if (dead && !joining_.empty() && lastCode_ == joining_) {
		lastCode_.clear();
		Changed();
	}
	listRefresh_ = listRefresh_ || (dead && joinFromList_);
	joining_.clear();
	joinFromList_ = false;
}

// The one name (B3): the bridge's, as xlive cleaned it, once seated; Settings' before. The room, the public list and the
// create screen all show it.
std::string Online::SelfName(const native::Inputs& in) const { return in.seated ? NameOf(in.self) : preferences_.displayName; }

std::optional<std::string> Online::TakePublicListing(const native::Inputs& in) {
	const room::Client* c = Client();
	const room::State* s = c ? c->Room() : nullptr;
	const bool wants = s && s->listed && c->IsHost() && in.seated;
	// Reset the edge on a new room (rooms_ advanced since we last spoke) so a freshly created public room re-sends.
	if (publicEpoch_ != rooms_) { publicEpoch_ = rooms_; publicListed_ = false; }
	if (wants == publicListed_) return std::nullopt;
	publicListed_ = wants;
	// Unlist exactly once on the first seated frame too (matches the old `wants || in.seated` guard).
	if (!wants && !in.seated) return std::nullopt;
	return wants ? in.version + " " + SelfName(in) : std::string();
}

const sf4e::ui::ShellView& Online::View(const native::Inputs& in) {
	auto& v = view_;
	const ui::NativeRoomView life = lifecycle_.View(in);
	const room::State* state = client_ ? client_->Room() : nullptr;
	const bool idle = life.phase == ui::NativePhase::Home;
	const bool joined = life.phase == ui::NativePhase::InRoom && (state || life.hub || (client_ && client_->HostSilent()) || life.isHost);
	v.preferences = preferences_;
	v.preferences.roomShowChat = false; // SFxT's room has no chat yet
	v.canEditPreferences = idle;
	v.settingsError = settingsError_;
	// The last room, on Join (Frame offers it as a link the player checks, then joins).
	v.pendingJoinLink = joinOffer_;
	v.pendingJoinSequence = joinOffers_;
	v.pendingJoinDirect = false;
	v.canOpenRoom = idle && life.canOpen;
	v.error = !in.blocked.empty() ? in.blocked : !closed_.empty() ? closed_ : !problem_.empty() ? problem_ : client_ ? lobbyProblem_ : std::string();
	// BETA3: what the room waits for (the way to the game's lobby, the members it still needs there), under any error.
	v.padHint = !progress_.empty() ? progress_ : client_ ? lobbyWaiting_ : std::string();
	v.session = {};
	v.session.room = idle ? net::RoomState::Idle : joined ? net::RoomState::Joined : net::RoomState::Opening;
	v.session.control = joined ? net::Health::Healthy : idle ? net::Health::Offline : net::Health::Connecting;
	v.session.gameplay = v.session.control;
	v.session.generation.room = rooms_;
	v.session.isHost = life.isHost;
	if (state && state->phase == room::Phase::Playing && state->match && state->match->Fights(client_->Self()))
		v.session.match = net::MatchState::Playing;

	if (!joined) v.room = {};
	else if (state) v.room = SnapshotOf(*state, client_->Self());
	else v.room = PresenceOf(in, life.isHost && in.seated ? in.self.seat : 0);
	if (joined) v.room.roomEpoch = rooms_;
	v.invitation = joined ? life.code : std::string();
	v.shortInvitation = v.invitation.size() <= ui::kShortCodeMax ? v.invitation : std::string();
	v.shortInvitationPending = joined && v.invitation.empty();
	const E::Member* local = E::FindMember(v.room, v.room.localMember);
	v.localSlot = local && local->table == 0 ? local->seat : -1;
	v.canReady = state && state->phase == room::Phase::Lobby && state->SeatOf(client_->Self()) >= 0;
	// The room's delay row: the player's choice (the settings' one), locked while this machine fights. SFxT measures no
	// connection for a recommendation: its Auto is the sidecar's (DelayChoice.hxx).
	const room::Member* me = state ? state->Find(client_->Self()) : nullptr;
	const bool fighting = state && state->phase == room::Phase::Playing && state->match && state->match->Fights(client_->Self());
	v.selectedDelay = preferences_.inputDelay;
	v.delayLocked = fighting;
	v.canApplyDelay = me && !fighting;
	v.recommendedDelay = -1;
	v.memberLatency.clear();
	for (const EmberNetMember& m : in.members) {
		if (in.seated && m.seat == in.self.seat) continue;
		sf4e::session::MemberLatency l;
		l.incarnation = 1;
		const bool measured = m.up && m.rttMs >= 0 && m.rttMs < native::kRttUnknown;
		l.state = measured ? sf4e::session::MemberLatency::State::Value : sf4e::session::MemberLatency::State::Measuring;
		l.rttMs = measured ? static_cast<unsigned>(m.rttMs) : 0;
		v.memberLatency[IdOf(m.seat)] = l;
	}

	// The public list: one refresh more each time an asked-for fetch ends (at once when the bridge could not start).
	auto& list = v.publicRooms;
	list.bridge = kService;
	if (listPending_ && !in.listing) {
		++listed_;
		listPending_ = false;
	}
	list.loading = in.listing;
	list.listed = listed_;
	list.rooms = PublicRoomsOf(in.rooms, in.version);
	if (admission_) {
		const auto& asked = *admission_;
		list.answered = asked.request;
		list.failure.clear();
		list.admission = {};
		if (asked.op == net::tournament::Command::Op::RoomCreate) {
			list.admission.invitation = kCreatePublic;
			list.admission.room.name = SelfName(in) + "'s room";
		} else {
			const auto room = std::find_if(list.rooms.begin(), list.rooms.end(), [&](const auto& r) { return r.id == asked.roomId; });
			if (room == list.rooms.end()) list.failure = "room_closed";
			else if (room->locked) list.failure = "room_locked";
			else if (room->Full()) list.failure = "room_full";
			else list.admission.room = *room;
			list.admission.invitation = asked.roomId;
		}
		list.admission.ticket = kService;
		admission_.reset();
	}
	return v;
}

void Online::AnswerIdentity(const net::IdentityRequest& request) {
	// The stand-in service answers each Ember ID request at once (there is no ID to ask about).
	view_.identityTicket = request.ticket;
	view_.identityRequest = view_.identity.requestId = request.ticket + 100;
	view_.identity.ok = true;
}

void Online::AnswerPublic(const net::tournament::Command& command, const native::Inputs& in, std::vector<native::Effect>& out) {
	using Op = net::tournament::Command::Op;
	switch (command.op) {
	case Op::RoomList:
		out.push_back(lifecycle_.Apply({ui::NativeAction::Kind::Browse}, in));
		listPending_ = true;
		return;
	case Op::RoomTicket:
	case Op::RoomCreate:
		admission_ = command;
		view_.publicRooms.admitting = command.request;
		return;
	default: return;
	}
}

void Online::CarryRoom(const E::Action& action) {
	if (!client_) return;
	const room::State* s = client_->Room();
	switch (action.kind) {
	// Ember's queue is SFxT's line: a player who plays stands in it until seated; one who leaves it only watches.
	case E::ActionKind::Queue: client_->SetRole(room::Role::Play); return;
	case E::ActionKind::Unqueue:
	case E::ActionKind::Watch: client_->SetRole(room::Role::Watch); return;
	case E::ActionKind::Unwatch: return;
	case E::ActionKind::Unready: {
		const room::Member* me = s ? s->Find(client_->Self()) : nullptr;
		client_->SetReady(false, me ? me->delay : 0);
		return;
	}
	case E::ActionKind::SetRules:
		if (s) client_->SetRules(RoomRules(action.rules, s->rules));
		return;
	default: return; // chat, kicks, names, capacity, locks: SFxT's room has none of them
	}
}

void Online::ApplyDelay(int selected) {
	// Select on the row takes the connection check's recommendation, which SFxT does not make (-1): nothing changes.
	if (selected == sf4e::AutoInputDelayChoice) preferences_.autoInputDelay = true;
	else if (selected >= sf4e::MinimumInputDelay && selected <= sf4e::MaximumInputDelay) {
		preferences_.autoInputDelay = false;
		preferences_.inputDelay = selected;
	} else return;
	Changed();
	if (!client_) return;
	// The room refuses a fighter's change while it plays (RoomModel.cxx SetReady); the next Ready carries it then. Seated
	// members only, on purpose: in this shell a member in the line or watching carries its choice on its Ready once
	// seated. (SFxT's own shell sends it for any member not fighting, shell::Model::DelayMember; this one keeps its
	// behaviour until the glue goes.)
	if (const room::State* s = client_->Room())
		if (const room::Member* me = s->Find(client_->Self()); me && s->SeatOf(me->id) >= 0)
			client_->SetReady(me->ready, settings::RoomDelay(preferences_));
}

std::vector<native::Effect> Online::Carry(const ShellAction& a, const native::Inputs& in) {
	std::vector<native::Effect> out;
	const auto effect = [&](native::Effect e) { if (e.kind != native::Effect::Kind::None) out.push_back(std::move(e)); };
	// In the order Ember's runtime reads a request (sf4e__NetplayRuntime__Room.cxx Classify).
	if (a.identity.op != net::IdentityOp::None) { AnswerIdentity(a.identity); return out; }
	if (a.tournament.op != net::tournament::Command::Op::None) { AnswerPublic(a.tournament, in, out); return out; }
	if (a.roomSettings) { preferences_.CopyRoomSettings(a.preferences); Changed(); return out; }
	if (a.training != sf4e::TrainingEntry::None || a.leaveWatchedGame.Active() || a.discordAction != sf4e::discord::InviteAction::None ||
	    a.previewSoundVolume >= 0 || a.replay.mode != sf4e::replay::Mode::None || a.shortInvitation ||
	    a.padAction.kind != sf4e::gamepads::ControllerRequest::Kind::None || a.inputAction != sf4e::input::Action::None ||
	    a.service != sf4e::platform::ServiceAction::None || a.startTraining || a.selectionStep.field != ShellAction::SelectionStep::Field::None)
		return out; // the game's own, or Ember's services: nothing SFxT's room does
	using K = net::CommandKind;
	switch (a.command.kind) {
	// Host, join and leave are the native room's lifecycle (Lifecycle: it opens or ends this machine's side of the room);
	// the shell's own extras go around it.
	case K::HostRoom: {
		preferences_ = a.preferences;
		PinName();
		Changed();
		const native::Effect e = Lifecycle({ui::NativeAction::Kind::Host}, in);
		if (e.kind == native::Effect::Kind::Host)
			client_->SetRules(HostRules(a.preferences.tableRules, client_->Room() ? client_->Room()->rules : room::Rules{}, a.preferences.roomDelayPolicy));
		effect(e);
		return out;
	}
	case K::JoinInvite: {
		if (a.command.invitation == kCreatePublic) {
			const native::Effect e = Lifecycle({ui::NativeAction::Kind::Host}, in);
			if (e.kind == native::Effect::Kind::Host) {
				client_->SetRules(HostRules(a.preferences.publicTableRules, room::Rules{}, a.preferences.roomDelayPolicy));
				// Listed at once: RoomLink says the bridge's `!public` words once the bridge seats this host.
				client_->SetListed(true);
			}
			effect(e);
			return out;
		}
		effect(Lifecycle({ui::NativeAction::Kind::Join, a.command.invitation}, in));
		return out;
	}
	case K::LeaveRoom: effect(Lifecycle({ui::NativeAction::Kind::Leave}, in)); return out;
	case K::Ready:
	case K::Rematch:
		// Ready carries the player's delay choice (Settings, or the room's delay row): Auto, or its frames.
		if (client_) client_->SetReady(true, a.selectedDelay >= 0 ? (std::min)(a.selectedDelay, room::kMaxDelay) : settings::RoomDelay(preferences_));
		return out;
	case K::ApplyDelay: ApplyDelay(a.selectedDelay); return out;
	case K::RoomAction: CarryRoom(a.roomAction); return out;
	case K::SavePreferences: preferences_ = a.preferences; PinName(); Changed(); return out;
	default: return out;
	}
}

native::Effect Online::Lifecycle(const ui::NativeAction& action, const native::Inputs& in) {
	const native::Effect e = lifecycle_.Apply(action, in);
	switch (e.kind) {
	case native::Effect::Kind::Join: {
		Open(native::Origin::Join, in);
		// The code as the room took it (NativeRoom trims it), for Join next time.
		if (e.text.size() <= settings::kMaxRoomCode && e.text != lastCode_) {
			lastCode_ = e.text;
			Changed();
		}
		joining_ = e.text;
		const std::string key = native::CodeKey(e.text);
		joinFromList_ = std::any_of(in.rooms.begin(), in.rooms.end(), [&](const ui::ListedRoom& r) { return native::CodeKey(r.code) == key; });
		break;
	}
	case native::Effect::Kind::Host: Open(native::Origin::Host, in); JoinEnded(false); break;
	case native::Effect::Kind::Leave: client_.reset(); JoinEnded(false); break;
	case native::Effect::Kind::List: listPending_ = true; break;
	default: break;
	}
	return e;
}

std::vector<native::Effect> Online::Frame(sf4e::ui::ApplicationShell& shell, const native::Inputs& in) {
	std::vector<native::Effect> out;
	auto& nav = shell.Navigation();
	// Ember's UI opens on Online play (a room's board once in one), Home under it.
	if (showOnline_) {
		showOnline_ = false;
		if (nav.Screen() == "home") nav.Push("online");
	}
	// Join opens with the last room's code in its box, once each time it opens, for the player to check and join.
	if (nav.Screen() != "join") joinOffered_ = false;
	else if (!joinOffered_) {
		joinOffered_ = true;
		if (!lastCode_.empty() && !client_) {
			joinOffer_ = lastCode_;
			++joinOffers_;
		}
	}
	const sf4e::ui::ShellView& v = View(in);
	bool open = true;
	shell.Draw(v, &open, [&](ShellAction action) {
		for (native::Effect& e : Carry(action, in)) out.push_back(std::move(e));
		return true;
	}, {});
	// Leaving a room takes Ember's shell Home; SFxT's goes on to Online play, as it opened.
	if (v.session.room == net::RoomState::Idle && lastRoom_ != net::RoomState::Idle) showOnline_ = true;
	lastRoom_ = v.session.room;
	if (!open) {
		out.push_back(lifecycle_.Apply({ui::NativeAction::Kind::Close}, in));
		nav.Home();
		showOnline_ = true;
	}
	return out;
}

} // namespace sfxt::ember
