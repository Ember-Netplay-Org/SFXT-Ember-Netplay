#include "NativeRoom.hxx"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <initializer_list>
#include <iterator>
#include <utility>

namespace sfxt::native {
namespace {

std::string Trim(const std::string& text) {
	const auto space = [](unsigned char c) { return std::isspace(c) != 0; };
	auto begin = std::find_if_not(text.begin(), text.end(), space);
	auto end = std::find_if_not(text.rbegin(), text.rend(), space).base();
	return begin < end ? std::string(begin, end) : std::string();
}

// "a.b.c.d": NetJoin takes one as a direct-IP join of the legacy room, which the native room has no use for.
bool LooksLikeIpv4(const std::string& text) {
	int parts = 0, digits = 0;
	for (char c : text) {
		if (c == '.') {
			if (!digits) return false;
			++parts;
			digits = 0;
		} else if (c >= '0' && c <= '9') {
			if (++digits > 3) return false;
		} else return false;
	}
	return parts == 3 && digits;
}

// The sidecar's ticket buffer (Sidecar.cxx g_ticket) holds 511 characters.
constexpr size_t kMaxCode = 511;

std::string NameOf(const EmberNetMember& m) {
	const std::string name(m.name, strnlen(m.name, sizeof m.name));
	return name.empty() ? "Player" : name;
}

bool SameSeat(const EmberNetMember& a, int seat, int gen) { return a.seat == seat && a.gen == gen; }

// NetFaultOf keys a status back to its fault by prefix (NativeRoom.hxx: "a status that starts with a fault's words is
// that fault"), so the mapping is sound only while every NetFaultWords value is non-empty and no value is a leading
// prefix of another -- otherwise an edit to one string would silently steer a status to the wrong fault or to None, in
// every TU that round-trips through the sidecar's status. These checks hold that invariant at build time, next to the
// words, so a careless edit breaks the build instead of a match. (A NetFault carried alongside the status would remove
// the parse entirely; this keeps the current string wire and the frozen Inputs::netStatus field.)
// Every fault but None, in enum order: the one list the check below and NetFaultOf use. The size and order checks tie
// it to the enum, whose last fault is BridgeStopped (NativeRoom.hxx): a new fault goes before it in both places.
constexpr NetFault kAllFaults[] = {NetFault::NoBridge,        NetFault::OldBridge, NetFault::BridgePortBusy,  NetFault::UnknownCode,
                                   NetFault::NotACode,        NetFault::CodeBusy,  NetFault::CodeUnreachable, NetFault::HostUnreachable,
                                   NetFault::BridgeStopped};
static_assert(std::size(kAllFaults) == static_cast<std::size_t>(NetFault::BridgeStopped), "kAllFaults: one entry per NetFault but None");
constexpr bool InEnumOrder() {
	for (std::size_t i = 0; i < std::size(kAllFaults); ++i)
		if (kAllFaults[i] != static_cast<NetFault>(i + 1)) return false;
	return true;
}
static_assert(InEnumOrder(), "kAllFaults: every NetFault but None, in enum order");

constexpr bool IsPrefixOf(std::string_view a, std::string_view b) {
	return a.size() <= b.size() && b.substr(0, a.size()) == a;
}
constexpr bool NetFaultWordsAreUnambiguous() {
	for (NetFault a : kAllFaults) {
		const std::string_view wa = NetFaultWords(a);
		if (wa.empty()) return false; // an empty words string would match every status
		for (NetFault b : kAllFaults)
			if (a != b && IsPrefixOf(NetFaultWords(a), NetFaultWords(b))) return false; // a shadows b in the loop
	}
	return true;
}
static_assert(NetFaultWordsAreUnambiguous(),
              "NetFaultWords: each value must be non-empty and no value a prefix of another, or NetFaultOf misclassifies");

} // namespace

ui::PingBand PingOf(const EmberNetMember& member, bool self) {
	if (self || !member.up) return ui::PingBand::None;
	if (member.rttMs < 0 || member.rttMs >= kRttUnknown) return ui::PingBand::Measuring;
	return member.rttMs < 80 ? ui::PingBand::Good : member.rttMs < 150 ? ui::PingBand::Fair : ui::PingBand::Poor;
}

std::string CodeKey(std::string_view code) {
	std::string key;
	for (const char c : code)
		if (std::isalnum(static_cast<unsigned char>(c))) key += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
	return key;
}

std::string ShownCode(std::string_view code) {
	const std::string key = CodeKey(code);
	if (key.size() != 12 || code.size() > ui::kShortCodeMax) return std::string(code);
	return key.substr(0, 4) + "-" + key.substr(4, 4) + "-" + key.substr(8, 4);
}

NetFault NetFaultOf(std::string_view status) {
	for (NetFault fault : kAllFaults)
		if (status.rfind(NetFaultWords(fault), 0) == 0) return fault;
	return NetFault::None;
}

Room::Room(Origin boot, std::string bootCode) : origin_(boot), code_(boot == Origin::Join ? std::move(bootCode) : std::string()) {}

// The seat left behind counts only until the player hosts or joins again: a new room may hand out the same seat and
// generation (both start over with each bridge).
bool Room::Seated(const Inputs& in) const { return in.seated && !(origin_ == Origin::None && SameSeat(in.self, leftSeat_, leftGen_)); }

ui::NativeRoomView Room::View(const Inputs& in) const {
	ui::NativeRoomView v;
	const bool seated = Seated(in);
	v.phase = seated ? ui::NativePhase::InRoom : origin_ != Origin::None ? ui::NativePhase::Joining : ui::NativePhase::Home;
	v.isHost = origin_ == Origin::Host;
	v.hub = origin_ == Origin::Hub;
	v.isPublic = v.isHost && public_;
	v.canOpen = in.blocked.empty();
	v.canLeave = origin_ == Origin::Host || origin_ == Origin::Join;
	v.code = v.isHost ? in.ticket : origin_ == Origin::Join ? ShownCode(code_) : std::string();
	if (v.isHost && !v.code.empty()) v.codeNote = in.codeNote;
	v.rooms = in.rooms;
	v.listing = in.listing;
	v.version = in.version;

	if (seated) {
		// The host's bridge seats its own xlive first (lowest free seat, I1), so a joiner's host is seat 0; the hub
		// has no room host.
		const int hostSeat = v.isHost ? in.self.seat : origin_ == Origin::Join ? 0 : -1;
		std::vector<EmberNetMember> members = in.members;
		if (std::none_of(members.begin(), members.end(), [&](const EmberNetMember& m) { return m.seat == in.self.seat; }))
			members.push_back(in.self);
		std::stable_sort(members.begin(), members.end(), [](const EmberNetMember& a, const EmberNetMember& b) { return a.seat < b.seat; });
		for (const EmberNetMember& m : members) {
			if (m.seat < 0 || m.seat >= kMaxMembers || (!v.members.empty() && v.members.back().seat == m.seat)) continue;
			ui::NativeMember row;
			row.seat = m.seat;
			row.name = NameOf(m);
			row.self = m.seat == in.self.seat;
			row.host = m.seat == hostSeat;
			row.up = row.self || m.up != 0;
			row.ping = PingOf(m, row.self);
			row.rttMs = row.ping == ui::PingBand::None || row.ping == ui::PingBand::Measuring ? -1 : m.rttMs;
			v.members.push_back(std::move(row));
		}
		const auto up = std::count_if(v.members.begin(), v.members.end(), [](const ui::NativeMember& m) { return m.up; });
		v.status = std::to_string(up) + " of " + std::to_string(kMaxMembers) + " in the room";
		// ">" for the arrow: the UI font has no glyph for one (Ember's UiGlyphRanges).
		v.hint = "Now open LIVE Battle > Online Battle > Endless";
	} else if (origin_ == Origin::Hub) {
		v.status = "Waiting for the hub (sfxt-bridge hub)";
	} else if (origin_ == Origin::Host) {
		v.status = "Opening your room (" + in.netStatus + ")";
	} else if (origin_ == Origin::Join) {
		v.status = "Joining " + code_ + " (" + in.netStatus + ")";
	} else {
		v.status = !in.blocked.empty() ? in.blocked
		           : !in.warning.empty() ? in.warning
		                                 : "Not in a room.";
	}
	if (!notice_.empty()) v.status = notice_;
	return v;
}

Effect Room::Apply(const ui::NativeAction& action, const Inputs& in) {
	using Kind = ui::NativeAction::Kind;
	notice_.clear();
	switch (action.kind) {
	case Kind::Host:
	case Kind::Join: {
		if (!in.blocked.empty()) {
			notice_ = in.blocked;
			return {};
		}
		if (origin_ != Origin::None) return {}; // one room at a time: Leave first
		if (action.kind == Kind::Host) {
			origin_ = Origin::Host;
			public_ = false;
			sessionNoted_ = false;
			return {Effect::Kind::Host};
		}
		const std::string code = Trim(action.text);
		if (code.empty()) notice_ = "Copy a room code first: Join pastes it.";
		else if (code.size() > kMaxCode || LooksLikeIpv4(code)) notice_ = "That is not a room code.";
		if (!notice_.empty()) return {};
		const std::string key = CodeKey(code);
		const bool own = std::any_of(hosted_.begin(), hosted_.end(), [&](const std::string& h) { return CodeKey(h) == key; });
		if (own && warned_ != key) {
			warned_ = key;
			notice_ = kOwnRoomNotice;
			return {};
		}
		warned_.clear();
		origin_ = Origin::Join;
		code_ = code;
		return {Effect::Kind::Join, code};
	}
	case Kind::Browse: return {Effect::Kind::List};
	case Kind::Leave:
		if (origin_ != Origin::Host && origin_ != Origin::Join) return {};
		leftSeat_ = in.seated ? in.self.seat : -1;
		leftGen_ = in.seated ? in.self.gen : -1;
		origin_ = Origin::None;
		code_.clear();
		public_ = false;
		return {Effect::Kind::Leave};
	case Kind::SetPublic:
		if (origin_ != Origin::Host || !Seated(in) || action.on == public_) return {};
		public_ = action.on;
		return {Effect::Kind::SetPublic, public_ ? in.version + " " + NameOf(in.self) : std::string()};
	case Kind::Close: return {Effect::Kind::Close};
	}
	return {};
}

bool Room::NoteHosted(const std::string& code) {
	const std::string key = CodeKey(code);
	if (key.empty() || std::any_of(hosted_.begin(), hosted_.end(), [&](const std::string& h) { return CodeKey(h) == key; })) return false;
	if (sessionNoted_ && !hosted_.empty()) {
		hosted_.back() = code; // the session's code after its ticket
		return true;
	}
	sessionNoted_ = true;
	hosted_.push_back(code);
	if (hosted_.size() > kHostedKept) hosted_.erase(hosted_.begin());
	return true;
}

void Room::SetHosted(std::vector<std::string> codes) {
	hosted_.clear();
	for (const std::string& code : codes) {
		const std::string key = CodeKey(code);
		if (key.empty() || std::any_of(hosted_.begin(), hosted_.end(), [&](const std::string& h) { return CodeKey(h) == key; })) continue;
		hosted_.push_back(code);
		if (hosted_.size() > kHostedKept) hosted_.erase(hosted_.begin());
	}
	sessionNoted_ = false;
}

} // namespace sfxt::native
