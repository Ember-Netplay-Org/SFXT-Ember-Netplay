// One machine's side of the room over its lines (RoomClient.hxx).
#include "RoomClient.hxx"

#include "RoomProtocol.hxx"

#include <type_traits>
#include <utility>
#include <variant>

namespace sfxt::room {

Client Client::Host(std::string name, std::string fingerprint) { return Client(std::move(name), std::move(fingerprint), true); }
Client Client::Guest(std::string name, std::string fingerprint) { return Client(std::move(name), std::move(fingerprint), false); }

Client::Client(std::string name, std::string fingerprint, bool host) : name_(std::move(name)), fingerprint_(std::move(fingerprint)) {
	if (!host) return;
	authority_.emplace(name_, fingerprint_);
	self_ = kHostId;
}

const State* Client::Room() const { return IsHost() ? &authority_->Now() : state_ ? &*state_ : nullptr; }

bool Client::Refused(int seat) const { return seat >= 0 && seat < kMaxMembers && refused_[seat]; }

const std::string& Client::HelloFingerprint(int seat) const {
	static const std::string none;
	return seat >= 0 && seat < kMaxMembers ? hellos_[seat] : none;
}

bool Client::HostSilent() const { return !IsHost() && closed_.empty() && helloGen_ >= 0 && !state_ && now_ - helloAt_ >= kHelloWaitMs; }

const Peer* Client::PeerAt(int seat) const {
	for (const Peer& p : peers_)
		if (p.seat == seat) return &p;
	return nullptr;
}

void Client::OnMembers(std::uint32_t nowMs, int selfSeat, const std::vector<Peer>& peers) {
	peers_ = peers;
	if (IsHost()) {
		for (int seat = 1; seat < kMaxMembers; ++seat) {
			const Peer* peer = PeerAt(seat);
			if (!peer || !peer->up) refused_[seat] = false;
			int& gen = joined_[seat];
			if (gen < 0) continue;
			// A hello can come before the sidecar's next look at the members: that member's generation is adopted
			// when it shows. Gone is down, another generation on its seat, or no longer listed once it was.
			if (peer && peer->up && gen == 0) gen = peer->gen;
			if ((peer && (!peer->up || peer->gen != gen)) || (!peer && gen > 0)) {
				authority_->Leave(seat);
				gen = -1;
			}
		}
		return;
	}
	self_ = selfSeat;
	now_ = nowMs;
	if (!closed_.empty()) return;
	const Peer* host = PeerAt(kHostId);
	if (helloGen_ < 0) {
		if (host && host->up && self_ > 0) Hello(host->gen);
	} else if (!host || !host->up || host->gen != helloGen_) {
		Close("the host left");
	} else if (const Peer* mine = PeerAt(self_); mine && mine->gen != selfGen_) {
		// This seat came back as another generation under the same host: the host lets the old one go, and with it
		// whatever that one said.
		if (selfGen_ == 0) selfGen_ = mine->gen;
		else Hello(helloGen_);
	}
}

// The host takes a hello only from a seat it has not joined (Authority::Join refuses a member twice), so saying it
// again is safe; it is said again only on a change (a new state, a new generation), never per OnMembers.
void Client::Hello(int hostGen) {
	helloGen_ = hostGen;
	const Peer* mine = PeerAt(self_);
	selfGen_ = mine ? mine->gen : 0;
	helloAt_ = now_;
	sends_.push_back({kHostId, wire::Format(wire::Hello{fingerprint_, CleanName(name_, self_)})});
}

bool Client::OnLine(int from, std::string_view line) {
	const auto version = wire::VersionOf(line);
	if (!version) return false;
	if (from < 0 || from >= kMaxMembers) return true;
	if (!IsHost()) {
		if (!closed_.empty() || from != kHostId) return true; // a guest hears the host only
		if (*version != wire::kVersion) {
			Close("the host runs room version " + std::to_string(*version) + ", this game " + std::to_string(wire::kVersion) +
			      ": update both to the same Ember");
			return true;
		}
		if (auto next = wire::ParseState(line); next && (!state_ || next->revision > state_->revision)) {
			Observe(*next);
			state_ = std::move(next);
			// The host's room has no place for this machine: its hello was lost, or went to its seat's last generation.
			if (helloGen_ >= 0 && !state_->Find(self_)) Hello(helloGen_);
		}
		return true;
	}
	if (from == kHostId) return true;
	if (*version != wire::kVersion) {
		if (!refused_[from]) sends_.push_back({from, wire::FormatRefusal()});
		refused_[from] = true;
		return true;
	}
	const wire::Ask ask = wire::ParseAsk(line);
	if (const auto* hello = std::get_if<wire::Hello>(&ask)) {
		hellos_[from] = hello->fingerprint;
		const Peer* peer = PeerAt(from);
		if (joined_[from] < 0 && (!peer || peer->up) && authority_->Join(from, hello->name, hello->fingerprint) == Refusal::None)
			joined_[from] = peer ? peer->gen : 0;
		return true;
	}
	if (joined_[from] < 0) return true;
	std::visit(
	    [&](const auto& a) {
		    using T = std::decay_t<decltype(a)>;
		    if constexpr (std::is_same_v<T, wire::PickAsk>) authority_->SetPick(from, a.pick);
		    else if constexpr (std::is_same_v<T, wire::ReadyAsk>) authority_->SetReady(from, a.ready, a.delay);
		    else if constexpr (std::is_same_v<T, wire::RoleAsk>) authority_->SetRole(from, a.role);
		    else if constexpr (std::is_same_v<T, wire::Over>) authority_->Report(from, a.match, a.outcome, a.why);
	    },
	    ask);
	return true;
}

void Client::Ask(const std::string& line) {
	if (closed_.empty() && helloGen_ >= 0) sends_.push_back({kHostId, line});
}

void Client::SetPick(const Pick& pick) {
	if (IsHost()) authority_->SetPick(kHostId, pick);
	else Ask(wire::Format(wire::PickAsk{pick}));
}

void Client::SetReady(bool ready, int delay) {
	if (IsHost()) authority_->SetReady(kHostId, ready, delay);
	else Ask(wire::Format(wire::ReadyAsk{ready, delay}));
}

void Client::SetRole(Role role) {
	if (IsHost()) authority_->SetRole(kHostId, role);
	else Ask(wire::Format(wire::RoleAsk{role}));
}

void Client::SetRules(const Rules& rules) {
	if (IsHost()) authority_->SetRules(rules);
}

void Client::SetListed(bool listed) {
	if (IsHost()) authority_->SetListed(listed);
}

bool Client::Start(std::uint32_t random) { return IsHost() && authority_->Start(random).has_value(); }

void Client::Report(std::uint32_t match, Outcome outcome, const std::string& why) {
	if (IsHost()) authority_->Report(kHostId, match, outcome, why);
	else Ask(wire::Format(wire::Over{match, outcome, why}));
}

void Client::Close(std::string why) {
	closed_ = why;
	Event e;
	e.kind = Event::Kind::Closed;
	e.why = std::move(why);
	events_.push_back(std::move(e));
}

// Every machine sees a match start when its state first names it (a member that joins during a match sees that one
// too: the description says who fights and who watches), and a result when the last one changes. A guest's first
// state brings no result: that match was over before it came.
void Client::Observe(const State& next) {
	const State* prev = state_ ? &*state_ : nullptr;
	if (next.match && (!prev || !prev->match || prev->match->id != next.match->id)) {
		Event e;
		e.kind = Event::Kind::Start;
		e.match = *next.match;
		events_.push_back(std::move(e));
	}
	if (prev && next.last && (!prev->last || !(*prev->last == *next.last))) {
		Event e;
		e.kind = Event::Kind::Result;
		e.result = *next.last;
		events_.push_back(std::move(e));
	}
}

void Client::Publish() {
	if (!IsHost() || (state_ && state_->revision == authority_->Now().revision)) return;
	const State& now = authority_->Now();
	Observe(now);
	state_ = now;
	sends_.push_back({-1, wire::FormatState(now)});
}

std::vector<Send> Client::TakeSends() {
	Publish();
	return std::exchange(sends_, {});
}

std::vector<Event> Client::TakeEvents() {
	Publish();
	return std::exchange(events_, {});
}

} // namespace sfxt::room
