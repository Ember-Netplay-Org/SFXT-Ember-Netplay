#include "LobbyPairing.hxx"

#include <algorithm>
#include <cstdio>
#include <utility>

namespace sfxt::lobby {
namespace {

std::string Hex(uint32_t id) {
	if (id == kNoPlayer) return "-";
	char text[16];
	std::snprintf(text, sizeof text, "%08x", id);
	return text;
}

const QueueRecord* Find(const std::vector<QueueRecord>& queue, uint32_t id) {
	if (id == kNoPlayer) return nullptr;
	for (const QueueRecord& r : queue)
		if (r.id == id) return &r;
	return nullptr;
}

bool Contains(const Matchup& m, uint32_t id) { return id != kNoPlayer && std::find(m.begin(), m.end(), id) != m.end(); }

// A side of a matchup as a set (its order within the side does not matter to the teams).
bool SameSide(uint32_t a0, uint32_t a1, uint32_t b0, uint32_t b1) { return (a0 == b0 && a1 == b1) || (a0 == b1 && a1 == b0); }

std::string SeatsText(const Lineup& l) {
	const auto s = [](int seat) { return std::to_string(seat); };
	if (l.pairs) return "2v2 seats " + s(l.seats[0]) + "+" + s(l.seats[1]) + " vs " + s(l.seats[2]) + "+" + s(l.seats[3]);
	return "1v1 seats " + s(l.seats[0]) + " vs " + s(l.seats[2]);
}

} // namespace

std::string LobbyPlayerLine(uint32_t id) { return std::string(kLobbyPlayerPrefix) + Hex(id); }

std::optional<uint32_t> LobbyPlayerOf(std::string_view line) {
	if (line.substr(0, kLobbyPlayerPrefix.size()) != kLobbyPlayerPrefix) return std::nullopt;
	const std::string_view digits = line.substr(kLobbyPlayerPrefix.size());
	if (digits.empty() || digits.size() > 8) return std::nullopt;
	uint32_t id = 0;
	for (const char c : digits) {
		int v = -1;
		if (c >= '0' && c <= '9') v = c - '0';
		else if (c >= 'a' && c <= 'f') v = c - 'a' + 10;
		else if (c >= 'A' && c <= 'F') v = c - 'A' + 10;
		if (v < 0) return std::nullopt;
		id = id << 4 | static_cast<uint32_t>(v);
	}
	if (id == kNoPlayer) return std::nullopt;
	return id;
}

Matchup QueueFill(const std::vector<QueueRecord>& queue) {
	Matchup m = kNoMatchup;
	int units = 0;
	for (std::size_t i = 0; i < queue.size() && units < 2;) {
		const QueueRecord& r = queue[i++];
		if (r.busy) continue;
		m[2 * units] = r.id;
		if (r.partner != kNoPlayer) {
			m[2 * units + 1] = r.partner;
			++i; // the partner's own record follows (C 0xBAD270 takes it as read)
		}
		++units;
	}
	return m;
}

std::string DescribeMatchup(const Matchup& m) { return "{" + Hex(m[0]) + "," + Hex(m[1]) + "} vs {" + Hex(m[2]) + "," + Hex(m[3]) + "}"; }

void Pairing::SetSelf(int seat) { self_ = seat; }

void Pairing::OnPlayer(int seat, uint32_t id) {
	if (seat < 0 || seat >= kSeatCount || seat == self_ || ids_[seat] == id) return;
	ids_[seat] = id;
	Note("lobby: pairing: seat " + std::to_string(seat) + " is player " + Hex(id) + " in the lobby's session");
}

void Pairing::OnMemberGone(int seat) {
	if (seat >= 0 && seat < kSeatCount) ids_[seat] = kNoPlayer;
}

bool Pairing::TakeOwnChanged(uint32_t own) {
	if (own == own_) return false;
	own_ = own;
	return own != kNoPlayer;
}

uint32_t Pairing::IdOf(int seat) const {
	if (seat < 0 || seat >= kSeatCount) return kNoPlayer;
	return seat == self_ ? own_ : ids_[seat];
}

int Pairing::SeatOf(uint32_t id) const {
	if (id == kNoPlayer) return -1;
	for (int seat = 0; seat < kSeatCount; ++seat)
		if (IdOf(seat) == id) return seat;
	return -1;
}

void Pairing::SetLineup(const std::optional<Lineup>& lineup) {
	if (lineup == lineup_) return;
	lineup_ = lineup;
	mismatchSince_.reset();
	nudgedAt_.reset();
	requestedAt_.reset();
	pressedAt_.reset();
	requested_ = teamNoted_ = readyNoted_ = false;
	box_ = boxSince_ = 0;
	presses_ = 0;
	refusals_ = 0;
	refusedBox_ = 0;
	answeredAt_.reset();
	failedNoted_ = false;
	notedWanted_.reset();
	notedWhy_.clear();
	if (lineup_) Note("lobby: pairing: the room's match is " + SeatsText(*lineup_) + (self_ == 0 ? " (this machine pairs it)" : ""));
}

std::optional<Matchup> Pairing::Wanted(const std::vector<QueueRecord>& queue, std::string* why) const {
	const auto refuse = [&](std::string text) -> std::optional<Matchup> {
		if (why) *why = std::move(text);
		return std::nullopt;
	};
	if (!lineup_) return refuse("the room runs no match");
	if (self_ != 0) return refuse("not the room's host");
	Matchup ids = kNoMatchup;
	for (int i = 0; i < 4; ++i) {
		const int seat = lineup_->seats[i];
		if (seat < 0) continue;
		ids[i] = IdOf(seat);
		if (ids[i] == kNoPlayer) return refuse("seat " + std::to_string(seat) + " has not said its player id");
		const QueueRecord* r = Find(queue, ids[i]);
		if (!r) return refuse("seat " + std::to_string(seat) + " (player " + Hex(ids[i]) + ") is not in the lobby's queue");
		if (r->busy) return refuse("seat " + std::to_string(seat) + " (player " + Hex(ids[i]) + ") is busy in the lobby");
	}
	if (!lineup_->pairs) return Matchup{ids[0], kNoPlayer, ids[2], kNoPlayer};
	// 2v2: a side's partner only once the lobby has their team (until then the points alone, so they can form it).
	Matchup m = ids;
	for (int side = 0; side < 2; ++side) {
		const QueueRecord* point = Find(queue, ids[2 * side]);
		const QueueRecord* partner = Find(queue, ids[2 * side + 1]);
		if (!(point->partner == partner->id && partner->partner == point->id)) m[2 * side + 1] = kNoPlayer;
	}
	return m;
}

PairingAction Pairing::Frame(const PairingView& view, uint32_t now) {
	if (!view.running || !lineup_) return {};
	if (self_ == 0)
		if (const PairingAction a = HostNudge(view, now); a.kind != PairingAction::Kind::None) return a;
	if (lineup_->pairs) return Teams(view, now);
	return {};
}

PairingAction Pairing::HostNudge(const PairingView& view, uint32_t now) {
	std::string why;
	const std::optional<Matchup> wanted = Wanted(view.queue, &why);
	if (!wanted) {
		if (why != notedWhy_) Note("lobby: pairing: the game's queue pairs (" + why + ")");
		notedWhy_ = why;
		mismatchSince_.reset();
		return {};
	}
	notedWhy_.clear();
	if (*wanted == view.matchup) {
		if (notedWanted_ != wanted) Note("lobby: pairing: the lobby's matchup is the room's " + DescribeMatchup(*wanted));
		notedWanted_ = wanted;
		mismatchSince_.reset();
		return {};
	}
	// A team request runs: its answer changes the queue, and the lobby's own countdown waits for it too (C 0xAA8810).
	for (const QueueRecord& r : view.queue)
		if (r.pending != kNoPlayer) return {};
	if (!mismatchSince_) {
		mismatchSince_ = now;
		return {};
	}
	if (now - *mismatchSince_ < kNudgeAfterMs || (nudgedAt_ && now - *nudgedAt_ < kNudgeEveryMs)) return {};
	// Any requeue makes the queue fill run (msg 7 to every member, C 0xADC3D0, then the host's fill and its matchup);
	// one outside the room's match moves no one the match needs.
	uint32_t pick = kNoPlayer;
	for (const QueueRecord& r : view.queue)
		if (!r.busy && !Contains(*wanted, r.id)) {
			pick = r.id;
			break;
		}
	if (pick == kNoPlayer)
		for (const QueueRecord& r : view.queue)
			if (!r.busy && r.partner == kNoPlayer) {
				pick = r.id;
				break;
			}
	if (pick == kNoPlayer) return {};
	nudgedAt_ = now;
	Note("lobby: pairing: the lobby's matchup " + DescribeMatchup(view.matchup) + " is not the room's " + DescribeMatchup(*wanted) +
	     ": player " + Hex(pick) + " to the back of the queue, so the queue fill runs again");
	return {PairingAction::Kind::Requeue, pick};
}

// One answer to the team box up now (a partner's Yes, a point's OK on a refusal): once it has been idle kBoxSettleMs,
// again every kBoxRetryMs while the same box stays up, kBoxPresses at most. `what` is the note after the handle.
PairingAction Pairing::Answer(const PairingView& view, uint32_t now, PairingAction::Kind kind, const std::string& what) {
	if (box_ != view.requestBox) {
		box_ = view.requestBox;
		boxSince_ = now; // box_ (a handle, never 0 here) says it is set
		pressedAt_.reset();
		presses_ = 0;
	}
	if (presses_ >= kBoxPresses) return {};
	if (pressedAt_ ? now - *pressedAt_ < kBoxRetryMs : now - boxSince_ < kBoxSettleMs) return {};
	++presses_;
	pressedAt_ = now;
	char handle[16];
	std::snprintf(handle, sizeof handle, "0x%x", view.requestBox);
	const bool yes = kind == PairingAction::Kind::Accept;
	Note(std::string("lobby: pairing: ") + (yes ? "Yes" : "OK") + " on the team box (handle " + handle + ", " + (yes ? "try " : "press ") +
	     std::to_string(presses_) + "): " + what);
	if (presses_ == kBoxPresses) Note(std::string("lobby: pairing: the team box (handle ") + handle + ") is still up after " + std::to_string(kBoxPresses) +
	                                  " tries: left to the player");
	return {kind, view.requestBox};
}

// The partner (2V2-FIX): the room's point's request (NOB_0209) answered Yes as its Yes button does, never by the pad's
// Confirm (the box's default button is No: 0xAACA40 opens it with 1, and the runs of 2026-11-10 saw every Confirm
// refuse). A Yes with no team after kTeamAfterYesMs says so once.
PairingAction Pairing::PartnerTeams(const PairingView& view, uint32_t now, const QueueRecord& me, int pointSeat) {
	const uint32_t point = IdOf(pointSeat);
	if (point == kNoPlayer) return {};
	if (me.partner == point) {
		if (!teamNoted_) Note("lobby: pairing: team with seat " + std::to_string(pointSeat) + " (player " + Hex(point) + ") formed");
		teamNoted_ = true;
		answeredAt_.reset();
		return {};
	}
	const bool boxUp = view.requestBox && view.boxTakesInput && view.boxHandle == view.requestBox;
	if (view.requestWith == point && boxUp) {
		const std::string defaults = view.boxDefault == 0 ? "Yes" : view.boxDefault == 1 ? "No" : view.boxDefault < 0 ? "unread" : std::to_string(view.boxDefault);
		PairingAction a = Answer(view, now, PairingAction::Kind::Accept,
		                         "the room's point (seat " + std::to_string(pointSeat) + ", player " + Hex(point) + ") asks for this team (the box's default: " +
		                             defaults + ")");
		if (a.kind != PairingAction::Kind::None && !answeredAt_) answeredAt_ = now;
		return a;
	}
	if (answeredAt_ && !failedNoted_ && now - *answeredAt_ >= kTeamAfterYesMs) {
		failedNoted_ = true;
		Note("lobby: pairing: FAILED: Yes to the room's point (seat " + std::to_string(pointSeat) + ", player " + Hex(point) + ") " +
		     std::to_string(kTeamAfterYesMs / 1000) + " s ago and still no team in the lobby's queue (this record's partner " + Hex(me.partner) +
		     "): the 2v2 cannot start");
	}
	return {};
}

PairingAction Pairing::Teams(const PairingView& view, uint32_t now) {
	const auto at = std::find(lineup_->seats.begin(), lineup_->seats.end(), self_);
	if (self_ < 0 || at == lineup_->seats.end() || view.self == kNoPlayer) return {};
	const int index = static_cast<int>(at - lineup_->seats.begin());
	const QueueRecord* me = Find(view.queue, view.self);
	if (!me) return {};
	if (index % 2 == 1) return PartnerTeams(view, now, *me, lineup_->seats[index - 1]);
	const bool boxUp = view.requestBox && view.boxTakesInput && view.boxHandle == view.requestBox;
	const int partnerSeat = lineup_->seats[index + 1];
	const uint32_t partnerId = IdOf(partnerSeat);
	if (partnerId == kNoPlayer) return {};
	if (me->partner == partnerId) {
		if (!teamNoted_) Note("lobby: pairing: team with seat " + std::to_string(partnerSeat) + " (player " + Hex(partnerId) + ") formed");
		teamNoted_ = true;
		requested_ = false;
		return {};
	}
	// A request the partner refused leaves its box (NOB_0208, 0xAA81D0) up on the point: counted once per box, then OK.
	if (requested_ && view.requestWith == kNoPlayer && boxUp) {
		if (refusedBox_ != view.requestBox) {
			refusedBox_ = view.requestBox;
			++refusals_;
			const std::string who = "seat " + std::to_string(partnerSeat) + " (player " + Hex(partnerId) + ")";
			// 0xAA81D0(1) comes from the answer (0xAA9CB0: msg 9 with -1, the partner's box answered No) or from the
			// partner leaving with the request pending (0xAA9D60): its record still in the queue says which.
			const QueueRecord* partner = Find(view.queue, partnerId);
			const char* reason = !partner ? "left the lobby (0xAA9D60)" :
			                     partner->busy ? "answered No (msg 9 with -1, 0xAA9CB0) and is busy in the lobby" :
			                                     "answered No (msg 9 with -1, 0xAA9CB0: a Confirm on its box's default No, or an older build)";
			Note("lobby: pairing: the team request was refused (ID_DLG_NOB_0208, refusal " + std::to_string(refusals_) + "): " + who + " " + reason);
			if (refusals_ == kRefusalsFailed)
				Note("lobby: pairing: FAILED: " + who + " refused the team " + std::to_string(refusals_) +
				     " times: the 2v2 cannot start until it takes it (a partner on an older build answers its box with the pad's "
				     "Confirm, which takes the box's default No); asking again every " +
				     std::to_string(kRequestEveryMs / 1000) + " s");
		}
		return Answer(view, now, PairingAction::Kind::Confirm, "the request was not taken");
	}
	if (view.requestWith != kNoPlayer || me->pending != kNoPlayer || me->partner != kNoPlayer) return {};
	// Form Team's own checks (C 0xAA8F30): this machine is in the matchup with its side alone, the partner is not in
	// it, in the lobby, not busy and in no team.
	const int pos = static_cast<int>(std::find(view.matchup.begin(), view.matchup.end(), view.self) - view.matchup.begin());
	if (pos >= 4) return {};
	const int side = pos / 2;
	if (view.matchup[2 * side] != kNoPlayer && view.matchup[2 * side + 1] != kNoPlayer) return {};
	const QueueRecord* partner = Find(view.queue, partnerId);
	if (!partner || partner->partner != kNoPlayer || partner->busy || partner->phase != 1 || Contains(view.matchup, partnerId)) return {};
	if (requestedAt_ && now - *requestedAt_ < kRequestEveryMs) return {};
	requestedAt_ = now;
	requested_ = true;
	Note("lobby: pairing: Form Team with seat " + std::to_string(partnerSeat) + " (player " + Hex(partnerId) + "), the room's partner");
	return {PairingAction::Kind::FormTeam, partnerId};
}

bool Pairing::ReadyAllowed(const PairingView& view) {
	if (!lineup_ || !lineup_->pairs) return true;
	std::array<uint32_t, 4> ids{};
	for (int i = 0; i < 4; ++i)
		if ((ids[i] = IdOf(lineup_->seats[i])) == kNoPlayer) return false;
	const Matchup& m = view.matchup;
	const bool teams = (SameSide(m[0], m[1], ids[0], ids[1]) && SameSide(m[2], m[3], ids[2], ids[3])) ||
	                   (SameSide(m[0], m[1], ids[2], ids[3]) && SameSide(m[2], m[3], ids[0], ids[1]));
	if (teams && !readyNoted_) Note("lobby: pairing: the lobby's matchup " + DescribeMatchup(m) + " is the room's two teams: Ready");
	readyNoted_ = readyNoted_ || teams;
	return teams;
}

std::vector<std::string> Pairing::TakeNotes() { return std::exchange(notes_, {}); }

} // namespace sfxt::lobby
