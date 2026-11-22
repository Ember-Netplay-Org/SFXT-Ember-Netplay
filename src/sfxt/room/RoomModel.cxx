// The SFxT room's model (RoomModel.hxx): the host's Authority, after SF4 Ember's RoomAuthority (RoomModel.cxx:
// SeatQueued, FillVacancy, CompleteSet) on one table.
#include "RoomModel.hxx"

#include <algorithm>
#include <iterator>
#include <utility>

namespace sfxt::room {
namespace {

template <class T, std::size_t N>
bool Offered(const T (&values)[N], int value) {
	return std::find(std::begin(values), std::end(values), value) != std::end(values);
}

void Erase(std::vector<int>& ids, int id) { ids.erase(std::remove(ids.begin(), ids.end(), id), ids.end()); }

bool Contains(const std::vector<int>& ids, int id) { return std::find(ids.begin(), ids.end(), id) != ids.end(); }

// The game's select slot of a table seat's fighter in 2v2: side 1 is slots 0 and 1, P1 its point and P3 its partner.
int PairsSlot(int seat) { return SideOfSeat(seat) * 2 + seat / 2; }

} // namespace

bool ValidFighter(const Fighter& f) {
	if (f.chara.size() != 3) return false;
	for (const char c : f.chara)
		if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) return false;
	return f.costume >= 0 && f.costume < kCostumes && f.colour >= 0 && f.colour < kColours;
}

const std::vector<std::string>& Stages() {
	static const std::vector<std::string> stages = {"UWZ", "JUR", "ELV", "DET", "HFP", "BFU", "MAD", "MSR", "ANT", "PDB"};
	return stages;
}

bool Rules::Valid() const {
	const auto& stages = Stages();
	return mode <= Mode::Pairs && Offered(kRoundCounts, rounds) && Offered(kTimers, timer) &&
	       (stage.empty() || std::find(stages.begin(), stages.end(), stage) != stages.end()) && delay <= DelayPolicy::Own &&
	       rotation <= Rotation::BothRotate && firstTo >= 1 && firstTo <= kMaxFirstTo;
}

int Match::SideOf(int member) const {
	if (member == kNoMember) return -1;
	for (int slot = 0; slot < kSlots; ++slot)
		if (slots[slot].member == member) return slot / 2;
	return -1;
}

bool Match::Watches(int member) const { return Contains(spectators, member); }

const Member* State::Find(int id) const {
	for (const Member& m : members)
		if (m.id == id) return &m;
	return nullptr;
}

int State::SeatOf(int member) const {
	if (member == kNoMember) return -1;
	for (int seat = 0; seat < kSeats; ++seat)
		if (table.seats[seat] == member) return seat;
	return -1;
}

int State::PlaceOf(int member) const {
	const auto at = std::find(table.line.begin(), table.line.end(), member);
	return at == table.line.end() ? -1 : static_cast<int>(at - table.line.begin());
}

const char* Why(Refusal refusal) {
	switch (refusal) {
	case Refusal::None: return "";
	case Refusal::NotMember: return "not in the room";
	case Refusal::Full: return "the room is full";
	case Refusal::Taken: return "already in the room";
	case Refusal::Playing: return "not during the match";
	case Refusal::BadPick: return "that team cannot be played";
	case Refusal::BadRules: return "those rules cannot be played";
	case Refusal::BadDelay: return "that delay cannot be played";
	case Refusal::NotSeated: return "only seated players get ready";
	case Refusal::Differs: return "different game data";
	case Refusal::SeatsOpen: return "a seat is open";
	case Refusal::NotReady: return "a player is not ready";
	case Refusal::SameFighter: return "a team has one fighter twice";
	case Refusal::NotInMatch: return "not a fighter of the match";
	case Refusal::OtherMatch: return "not the running match";
	}
	return "";
}

namespace {

// Printable ASCII without the spaces around it, cut to `most` bytes.
std::string Printable(const std::string& text, std::size_t most) {
	std::string out;
	for (const char c : text)
		if (c >= 0x20 && c < 0x7F) out += c;
	const auto first = out.find_first_not_of(' ');
	out = first == std::string::npos ? std::string() : out.substr(first, out.find_last_not_of(' ') - first + 1);
	if (out.size() > most) out.resize(most);
	return out;
}

} // namespace

std::string PlayerName(const std::string& name) { return Printable(name, kMaxNameBytes); }

std::string FixedPlayerName(const std::string& name) {
	std::string out;
	for (const char c : name)
		if (c >= 0x20 && c < 0x7F && out.size() < kMaxNameBytes) out += c;
	return out.empty() ? "Player" : out;
}

std::string CleanName(const std::string& name, int id) {
	const std::string out = PlayerName(name);
	return out.empty() ? "Player " + std::to_string(id + 1) : out;
}

std::string CleanWhy(const std::string& why) {
	const std::string out = Printable(why, kMaxWhyBytes);
	return out.empty() ? "the session did not open" : out;
}

std::vector<Machine> MachinesOf(const std::array<SlotPlay, kSlots>& slots, const std::vector<Member>& members) {
	std::vector<Machine> machines;
	for (int slot = 0; slot < kSlots; ++slot) {
		const int id = slots[slot].member;
		if (id == kNoMember) continue;
		auto at = std::find_if(machines.begin(), machines.end(), [&](const Machine& m) { return m.member == id; });
		if (at == machines.end()) {
			Machine machine;
			machine.member = id;
			for (const Member& m : members)
				if (m.id == id) machine.delay = m.delay;
			machines.push_back(machine);
			at = machines.end() - 1;
		}
		at->mask |= 1u << slot;
	}
	return machines;
}

Authority::Authority(std::string hostName, std::string fingerprint) : fingerprint_(std::move(fingerprint)) {
	Member host;
	host.id = kHostId;
	host.name = CleanName(hostName, kHostId);
	host.pick = {{"RYU", 0, 0}, {"KEN", 0, 0}};
	state_.members.push_back(host);
	Seat();
	Changed();
}

Member* Authority::Find(int id) {
	for (Member& m : state_.members)
		if (m.id == id) return &m;
	return nullptr;
}

Refusal Authority::Join(int id, std::string name, const std::string& fingerprint) {
	if (id < 0 || id >= kMaxMembers) return Refusal::NotMember;
	if (Find(id)) return Refusal::Taken;
	if (state_.members.size() >= static_cast<std::size_t>(kMaxMembers)) return Refusal::Full;
	Member m;
	m.id = id;
	m.name = CleanName(name, id);
	m.compatible = fingerprint == fingerprint_;
	m.pick = {{"KAZ", 0, 0}, {"JIN", 0, 0}};
	const auto at = std::lower_bound(state_.members.begin(), state_.members.end(), id, [](const Member& a, int b) { return a.id < b; });
	state_.members.insert(at, m);
	Seat();
	Changed();
	return Refusal::None;
}

void Authority::Leave(int id) {
	if (!Find(id)) return;
	const bool fought = state_.phase == Phase::Playing && state_.match->Fights(id);
	state_.members.erase(std::remove_if(state_.members.begin(), state_.members.end(), [&](const Member& m) { return m.id == id; }),
	                     state_.members.end());
	for (int& seat : state_.table.seats)
		if (seat == id) seat = kNoMember;
	Erase(state_.table.line, id);
	// The others of the match keep their seats; the leaver's opens for the line's front. A spectator gone is simply
	// not in the match any more (the state names members only).
	if (fought) Finish(Outcome::Abandoned);
	else if (state_.match) Erase(state_.match->spectators, id);
	Seat();
	Changed();
}

Refusal Authority::SetPick(int id, const Pick& pick) {
	Member* m = Find(id);
	if (!m) return Refusal::NotMember;
	if (state_.phase == Phase::Playing && state_.match->Fights(id)) return Refusal::Playing;
	if (!ValidFighter(pick.point) || !ValidFighter(pick.partner) || pick.point.chara == pick.partner.chara) return Refusal::BadPick;
	if (m->pick == pick) return Refusal::None;
	m->pick = pick;
	m->ready = false; // a new team is not what the others saw ready
	Changed();
	return Refusal::None;
}

Refusal Authority::SetReady(int id, bool ready, int delay) {
	Member* m = Find(id);
	if (!m) return Refusal::NotMember;
	if (delay < 0 || delay > kMaxDelay) return Refusal::BadDelay;
	// A fighter's delay is frozen while it plays: guests rebuild the match's machines from the members' delays
	// (wire::ParseState), so a change here would give them another delay choice than the host's GGPO session.
	if (state_.phase == Phase::Playing && state_.match->Fights(id)) return Refusal::Playing;
	if (!m->compatible) return Refusal::Differs;
	if (ready && state_.SeatOf(id) < 0) return Refusal::NotSeated;
	if (m->ready == ready && m->delay == delay) return Refusal::None;
	m->ready = ready;
	m->delay = delay;
	Changed();
	return Refusal::None;
}

Refusal Authority::SetRole(int id, Role role) {
	Member* m = Find(id);
	if (!m) return Refusal::NotMember;
	if (m->role == role) return Refusal::None;
	m->role = role;
	// BETA2-UI: any member, the host included, steps out of the line to watch and back in. A fighter of the running
	// match keeps its seat until that match is over (Seat); the rotation after it then gives the seat to the line.
	if (role == Role::Watch && !(state_.phase == Phase::Playing && state_.match->Fights(id))) {
		m->ready = false;
		for (int& seat : state_.table.seats)
			if (seat == id) seat = kNoMember;
	}
	Seat();
	Changed();
	return Refusal::None;
}

Refusal Authority::SetRules(const Rules& rules) {
	if (!rules.Valid()) return Refusal::BadRules;
	if (state_.phase == Phase::Playing) return Refusal::Playing;
	if (rules == state_.rules) return Refusal::None;
	// Other teams, or another set length: the set starts again.
	if (rules.mode != state_.rules.mode || rules.firstTo != state_.rules.firstTo) state_.table.score = {0, 0};
	state_.rules = rules;
	// The players got ready for the old rules.
	ClearReady();
	Seat();
	Changed();
	return Refusal::None;
}

void Authority::SetListed(bool listed) {
	if (state_.listed == listed) return;
	state_.listed = listed;
	Changed();
}

Refusal StartBlocker(const State& state) {
	if (state.phase == Phase::Playing) return Refusal::Playing;
	const int seats = SeatsIn(state.rules.mode);
	for (int seat = 0; seat < seats; ++seat)
		if (!state.Find(state.table.seats[seat])) return Refusal::SeatsOpen;
	for (int seat = 0; seat < seats; ++seat)
		if (!state.Find(state.table.seats[seat])->ready) return Refusal::NotReady;
	if (state.rules.mode == Mode::Pairs)
		for (int side = 0; side < 2; ++side)
			if (state.Find(state.table.seats[side])->pick.point.chara == state.Find(state.table.seats[side + 2])->pick.point.chara)
				return Refusal::SameFighter;
	return Refusal::None;
}

Refusal Authority::StartBlocker() const { return room::StartBlocker(state_); }

std::optional<Match> Authority::Start(std::uint32_t random) {
	if (StartBlocker() != Refusal::None) return std::nullopt;
	Match match;
	match.id = ++state_.matches;
	match.rules = state_.rules;
	const auto& stages = Stages();
	match.stage = state_.rules.stage.empty() ? stages[random % stages.size()] : state_.rules.stage;
	for (int seat = 0; seat < SeatsIn(state_.rules.mode); ++seat) {
		const Member& m = *state_.Find(state_.table.seats[seat]);
		if (state_.rules.mode == Mode::Pairs) {
			match.slots[PairsSlot(seat)] = {m.id, m.pick.point};
		} else {
			match.slots[seat * 2] = {m.id, m.pick.point};
			match.slots[seat * 2 + 1] = {m.id, m.pick.partner};
		}
	}
	match.machines = MachinesOf(match.slots, state_.members);
	for (const Member& m : state_.members)
		if (m.compatible && !match.Fights(m.id)) match.spectators.push_back(m.id);
	state_.phase = Phase::Playing;
	state_.match = match;
	Changed();
	return match;
}

Refusal Authority::Report(int from, std::uint32_t match, Outcome outcome, const std::string& why) {
	if (state_.phase != Phase::Playing || state_.match->id != match) return Refusal::OtherMatch;
	if (!state_.match->Fights(from)) return Refusal::NotInMatch;
	Finish(outcome, outcome == Outcome::Failed ? CleanWhy(why) : std::string());
	Seat();
	Changed();
	return Refusal::None;
}

// The match is over: the score, the members' records, and after a set the rotation (Ember's CompleteSet). The rotated
// go to the back of the line, winners first, so an empty line seats them again for a new set. A failed match was
// never played: the set, the records and the seats stay; only the ready flags go, so the host's start does not run
// into the same failure again by itself. Its id stays used (match ids only grow).
void Authority::Finish(Outcome outcome, std::string why) {
	Result result{state_.match->id, outcome, {}, std::move(why)};
	auto& table = state_.table;
	if (outcome == Outcome::Side1 || outcome == Outcome::Side2) {
		const int won = outcome == Outcome::Side1 ? 0 : 1;
		for (const SlotPlay& slot : state_.match->slots)
			if (slot.member != kNoMember && state_.match->SideOf(slot.member) == won &&
			    std::find(result.winners.begin(), result.winners.end(), slot.member) == result.winners.end())
				result.winners.push_back(slot.member);
		std::sort(result.winners.begin(), result.winners.end());
		++table.score[won];
		for (const int seated : table.seats)
			if (Member* m = Find(seated)) {
				const bool winner = state_.match->SideOf(seated) == won;
				++(winner ? m->wins : m->losses);
				m->streak = winner ? m->streak + 1 : 0;
			}
		if (table.score[won] >= state_.rules.firstTo) {
			table.score = {0, 0};
			std::vector<int> rotated;
			for (const bool winners : {true, false})
				for (int& seat : table.seats)
					if (seat != kNoMember && (state_.match->SideOf(seat) == won) == winners &&
					    !RotationKeeps(state_.rules.rotation, winners)) {
						rotated.push_back(seat);
						seat = kNoMember;
					}
			table.line.insert(table.line.end(), rotated.begin(), rotated.end());
		}
	} else if (outcome == Outcome::Abandoned) {
		table.score = {0, 0};
	}
	ClearReady();
	state_.phase = Phase::Lobby;
	state_.match.reset();
	state_.last = std::move(result);
}

void Authority::ClearReady() {
	for (Member& m : state_.members) m.ready = false;
}

void Authority::Seat() {
	auto& table = state_.table;
	const auto plays = [&](int id) {
		const Member* m = state_.Find(id);
		return m && m->role == Role::Play && m->compatible;
	};
	// Seated members stay where they are; anyone gone, watching or apart leaves, but a fighter of the running match
	// only once it is over (one who steps out to watch fights it to the end).
	const auto fights = [&](int id) { return state_.phase == Phase::Playing && state_.match->Fights(id) && state_.Find(id); };
	for (int& seat : table.seats)
		if (seat != kNoMember && !plays(seat) && !fights(seat)) seat = kNoMember;
	std::vector<int> line;
	for (const int id : table.line)
		if (plays(id) && state_.SeatOf(id) < 0 && !Contains(line, id)) line.push_back(id);
	for (const Member& m : state_.members)
		if (plays(m.id) && state_.SeatOf(m.id) < 0 && !Contains(line, m.id)) line.push_back(m.id);
	table.line = line;
	if (state_.phase == Phase::Playing) return;
	// A smaller table (2v2 to 1v1): P3 and P4 go to the front of the line, in seat order.
	std::vector<int> stood;
	for (int seat = SeatsIn(state_.rules.mode); seat < kSeats; ++seat)
		if (table.seats[seat] != kNoMember) stood.push_back(std::exchange(table.seats[seat], kNoMember));
	table.line.insert(table.line.begin(), stood.begin(), stood.end());
	for (int seat = 0; seat < SeatsIn(state_.rules.mode) && !table.line.empty(); ++seat)
		if (table.seats[seat] == kNoMember) {
			table.seats[seat] = table.line.front();
			table.line.erase(table.line.begin());
		}
}

} // namespace sfxt::room
