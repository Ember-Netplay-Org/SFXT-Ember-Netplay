// The room's lines (RoomProtocol.hxx).
#include "RoomProtocol.hxx"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <system_error>
#include <vector>

namespace sfxt::room::wire {
namespace {

constexpr std::string_view kPrefix = "room ";

// Splits on `sep`, empty parts included (a strict reader refuses them where they do not belong).
std::vector<std::string_view> Split(std::string_view text, char sep) {
	std::vector<std::string_view> parts;
	for (std::size_t at = 0;;) {
		const std::size_t next = text.find(sep, at);
		parts.push_back(text.substr(at, next == std::string_view::npos ? std::string_view::npos : next - at));
		if (next == std::string_view::npos) return parts;
		at = next + 1;
	}
}

// The whole field as a decimal number in [lo, hi]: no sign, no spaces.
template <class T>
bool Number(std::string_view field, T& value, long long lo, long long hi) {
	if (field.empty() || field.size() > 10 || field[0] == '+' || field[0] == '-') return false;
	long long n = 0;
	const auto [end, error] = std::from_chars(field.data(), field.data() + field.size(), n);
	if (error != std::errc{} || end != field.data() + field.size() || n < lo || n > hi) return false;
	value = static_cast<T>(n);
	return true;
}

bool Member(std::string_view field, int& id) { return Number(field, id, 0, kMaxMembers - 1); }

// A list of member ids, or "-" for none.
std::string Ids(const std::vector<int>& ids, char sep) {
	if (ids.empty()) return "-";
	std::string out;
	for (const int id : ids) out += (out.empty() ? "" : std::string(1, sep)) + std::to_string(id);
	return out;
}

bool ParseIds(std::string_view field, char sep, std::vector<int>& ids) {
	ids.clear();
	if (field == "-") return true;
	for (const auto part : Split(field, sep)) {
		int id = 0;
		if (!Member(part, id) || std::find(ids.begin(), ids.end(), id) != ids.end()) return false;
		ids.push_back(id);
	}
	return true;
}

// "<key>=<value>": the value of the field with that key.
bool Keyed(std::string_view field, std::string_view key, std::string_view& value) {
	if (field.size() <= key.size() || field.compare(0, key.size(), key) != 0 || field[key.size()] != '=') return false;
	value = field.substr(key.size() + 1);
	return !value.empty();
}

// A word from a fixed list: its index.
template <std::size_t N>
bool Word(std::string_view field, const char* const (&words)[N], int& index) {
	for (std::size_t i = 0; i < N; ++i)
		if (field == words[i]) {
			index = static_cast<int>(i);
			return true;
		}
	return false;
}

const char* const kModes[] = {"1v1", "2v2"};
const char* const kDelays[] = {"auto", "shared", "own"};
const char* const kRotations[] = {"winner", "loser", "both"};
const char* const kPhases[] = {"lobby", "playing"};
const char* const kRoles[] = {"play", "watch"};
const char* const kOutcomes[] = {"side1", "side2", "draw", "abandoned", "failed"};

std::string Head(const char* verb) { return std::string(kPrefix) + std::to_string(kVersion) + " " + verb; }

// The fields after "room <kVersion> <verb>", or nothing for any other line. A line ending in a space, or with two in
// a row, is not one this side wrote.
std::optional<std::vector<std::string_view>> Body(std::string_view line, std::string_view verb) {
	if (VersionOf(line) != kVersion) return std::nullopt;
	auto fields = Split(line, ' ');
	if (fields.size() < 3 || fields[2] != verb) return std::nullopt;
	for (const auto field : fields)
		if (field.empty()) return std::nullopt;
	fields.erase(fields.begin(), fields.begin() + 3);
	return fields;
}

std::string FormatSlot(const SlotPlay& slot) {
	return slot.member == kNoMember ? "-" : std::to_string(slot.member) + ":" + FormatFighter(slot.fighter);
}

bool ParseSlot(std::string_view field, SlotPlay& slot) {
	slot = {};
	if (field == "-") return true;
	const auto parts = Split(field, ':');
	if (parts.size() != 2 || !Member(parts[0], slot.member)) return false;
	const auto fighter = ParseFighter(parts[1]);
	if (!fighter) return false;
	slot.fighter = *fighter;
	return true;
}

std::string FormatMember(const room::Member& m) {
	char head[96];
	std::snprintf(head, sizeof head, "m=%d,%s,%s,%d,%d,%d,%d,%d,", m.id, kRoles[static_cast<int>(m.role)], m.compatible ? "ok" : "differs",
	              m.ready ? 1 : 0, m.delay, m.wins, m.losses, m.streak);
	return head + FormatFighter(m.pick.point) + "," + FormatFighter(m.pick.partner) + "," + Escape(m.name);
}

bool ParseMember(std::string_view field, room::Member& m) {
	std::string_view value;
	if (!Keyed(field, "m", value)) return false;
	const auto parts = Split(value, ',');
	int role = 0, ready = 0;
	if (parts.size() != 11 || !Member(parts[0], m.id) || !Word(parts[1], kRoles, role) || (parts[2] != "ok" && parts[2] != "differs") ||
	    !Number(parts[3], ready, 0, 1) || !Number(parts[4], m.delay, 0, kMaxDelay) || !Number(parts[5], m.wins, 0, 0x7FFFFFFF) ||
	    !Number(parts[6], m.losses, 0, 0x7FFFFFFF) || !Number(parts[7], m.streak, 0, 0x7FFFFFFF))
		return false;
	m.role = static_cast<Role>(role);
	m.compatible = parts[2] == "ok";
	m.ready = ready != 0;
	const auto point = ParseFighter(parts[8]), partner = ParseFighter(parts[9]);
	const auto name = Unescape(parts[10]);
	if (!point || !partner || !name || name->empty() || name->size() > kMaxNameBytes) return false;
	m.pick = {*point, *partner};
	m.name = *name;
	return true;
}

std::string FormatMatch(const std::optional<Match>& match) {
	if (!match) return "match=-";
	std::string out = "match=" + std::to_string(match->id) + "," + match->stage;
	for (const SlotPlay& slot : match->slots) out += "," + FormatSlot(slot);
	return out + "," + Ids(match->spectators, '.');
}

bool ParseMatch(std::string_view value, std::optional<Match>& match) {
	match.reset();
	if (value == "-") return true;
	const auto parts = Split(value, ',');
	Match m;
	if (parts.size() != 3 + kSlots || !Number(parts[0], m.id, 1, 0xFFFFFFFFll)) return false;
	m.stage = std::string(parts[1]);
	const auto& stages = Stages();
	if (std::find(stages.begin(), stages.end(), m.stage) == stages.end()) return false;
	for (int slot = 0; slot < kSlots; ++slot)
		if (!ParseSlot(parts[2 + slot], m.slots[slot])) return false;
	if (!ParseIds(parts[2 + kSlots], '.', m.spectators)) return false;
	match = m;
	return true;
}

// The room's invariants, as the Authority keeps them: what a guest relies on when it draws or starts a match.
bool Consistent(const State& s) {
	if (!s.rules.Valid() || s.members.empty() || s.members.size() > static_cast<std::size_t>(kMaxMembers)) return false;
	for (std::size_t i = 1; i < s.members.size(); ++i)
		if (s.members[i - 1].id >= s.members[i].id) return false;
	for (const room::Member& m : s.members)
		if (!ValidFighter(m.pick.point) || !ValidFighter(m.pick.partner)) return false;
	std::vector<int> placed;
	for (int seat = 0; seat < kSeats; ++seat) {
		const int id = s.table.seats[seat];
		if (id == kNoMember) continue;
		if (seat >= SeatsIn(s.rules.mode) || !s.Find(id) || std::find(placed.begin(), placed.end(), id) != placed.end()) return false;
		placed.push_back(id);
	}
	for (const int id : s.table.line)
		if (!s.Find(id) || std::find(placed.begin(), placed.end(), id) != placed.end()) return false;
	if ((s.phase == Phase::Playing) != s.match.has_value()) return false;
	if (s.last && s.last->match > s.matches) return false;
	if (s.match) {
		if (s.match->id != s.matches) return false;
		for (const SlotPlay& slot : s.match->slots)
			if (slot.member == kNoMember ? false : !s.Find(slot.member)) return false;
		for (const int id : s.match->spectators)
			if (!s.Find(id) || s.match->Fights(id)) return false;
	}
	return true;
}

} // namespace

std::optional<int> VersionOf(std::string_view line) {
	if (line.compare(0, kPrefix.size(), kPrefix) != 0) return std::nullopt;
	line.remove_prefix(kPrefix.size());
	const std::size_t space = line.find(' ');
	int version = 0;
	if (space == std::string_view::npos || !Number(line.substr(0, space), version, 1, 0x7FFFFFFF)) return std::nullopt;
	return version;
}

std::optional<int> RefusalOf(std::string_view line) {
	const auto version = VersionOf(line);
	if (!version) return std::nullopt;
	const auto fields = Split(line, ' ');
	if (fields.size() != 4 || fields[2] != "refuse" || fields[3] != "version") return std::nullopt;
	return version;
}

std::string FormatRefusal() { return Head("refuse version"); }

std::string Escape(std::string_view text) {
	static const char hex[] = "0123456789ABCDEF";
	std::string out;
	for (const char c : text) {
		const auto b = static_cast<unsigned char>(c);
		if ((b >= 'A' && b <= 'Z') || (b >= 'a' && b <= 'z') || (b >= '0' && b <= '9') || b == '.' || b == '_' || b == '~' || b == '-') {
			out += c;
		} else {
			out += '%';
			out += hex[b >> 4];
			out += hex[b & 15];
		}
	}
	return out;
}

std::optional<std::string> Unescape(std::string_view text) {
	const auto digit = [](char c) {
		return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
	};
	std::string out;
	for (std::size_t i = 0; i < text.size(); ++i) {
		if (text[i] != '%') {
			if (text[i] == ' ' || text[i] == ',' || text[i] == '=') return std::nullopt;
			out += text[i];
			continue;
		}
		if (i + 2 >= text.size()) return std::nullopt;
		const int hi = digit(text[i + 1]), lo = digit(text[i + 2]);
		if (hi < 0 || lo < 0) return std::nullopt;
		out += static_cast<char>(hi * 16 + lo);
		i += 2;
	}
	return out;
}

std::string FormatFighter(const Fighter& f) { return f.chara + "/" + std::to_string(f.costume) + "/" + std::to_string(f.colour); }

std::optional<Fighter> ParseFighter(std::string_view text) {
	const auto parts = Split(text, '/');
	Fighter f;
	if (parts.size() != 3 || !Number(parts[1], f.costume, 0, kCostumes - 1) || !Number(parts[2], f.colour, 0, kColours - 1)) return std::nullopt;
	f.chara = std::string(parts[0]);
	if (!ValidFighter(f)) return std::nullopt;
	return f;
}

std::string Format(const Hello& ask) { return Head("hello") + " " + Escape(ask.fingerprint) + " " + Escape(ask.name); }
std::string Format(const PickAsk& ask) { return Head("pick") + " " + FormatFighter(ask.pick.point) + " " + FormatFighter(ask.pick.partner); }
std::string Format(const ReadyAsk& ask) { return Head("ready") + (ask.ready ? " 1 " : " 0 ") + std::to_string(ask.delay); }
std::string Format(const RoleAsk& ask) { return Head("role") + " " + kRoles[static_cast<int>(ask.role)]; }
std::string Format(const Over& ask) {
	const std::string head = Head("over") + " " + std::to_string(ask.match) + " " + kOutcomes[static_cast<int>(ask.outcome)];
	return ask.outcome == Outcome::Failed ? head + " " + Escape(CleanWhy(ask.why)) : head;
}

Ask ParseAsk(std::string_view line) {
	if (const auto f = Body(line, "hello"); f && f->size() == 2) {
		auto fingerprint = Unescape((*f)[0]), name = Unescape((*f)[1]);
		if (fingerprint && name && fingerprint->size() <= kMaxFingerprintBytes) return Hello{*fingerprint, *name};
	} else if (const auto p = Body(line, "pick"); p && p->size() == 2) {
		const auto point = ParseFighter((*p)[0]), partner = ParseFighter((*p)[1]);
		if (point && partner) return PickAsk{{*point, *partner}};
	} else if (const auto r = Body(line, "ready"); r && r->size() == 2) {
		ReadyAsk ask;
		int ready = 0;
		if (Number((*r)[0], ready, 0, 1) && Number((*r)[1], ask.delay, 0, kMaxDelay)) {
			ask.ready = ready != 0;
			return ask;
		}
	} else if (const auto o = Body(line, "role"); o && o->size() == 1) {
		int role = 0;
		if (Word((*o)[0], kRoles, role)) return RoleAsk{static_cast<Role>(role)};
	} else if (const auto v = Body(line, "over"); v && (v->size() == 2 || v->size() == 3)) {
		Over ask;
		int outcome = 0;
		if (Number((*v)[0], ask.match, 1, 0xFFFFFFFFll) && Word((*v)[1], kOutcomes, outcome)) {
			ask.outcome = static_cast<Outcome>(outcome);
			// Only a failed match has a reason, and it has one.
			if ((ask.outcome == Outcome::Failed) != (v->size() == 3)) return std::monostate{};
			if (v->size() == 2) return ask;
			auto why = Unescape((*v)[2]);
			if (why && CleanWhy(*why) == *why) {
				ask.why = std::move(*why);
				return ask;
			}
		}
	}
	return std::monostate{};
}

std::string FormatState(const State& s) {
	const Rules& r = s.rules;
	std::vector<int> seats(s.table.seats.begin(), s.table.seats.end());
	std::string seatText;
	for (const int id : seats) seatText += (seatText.empty() ? "" : ",") + (id == kNoMember ? std::string("-") : std::to_string(id));
	char text[320];
	std::snprintf(text, sizeof text,
	              "state rev=%u mode=%s rounds=%d timer=%d stage=%s delay=%s rotation=%s firstto=%d listed=%d phase=%s matches=%u score=%d-%d",
	              s.revision, kModes[static_cast<int>(r.mode)], r.rounds, r.timer, r.stage.empty() ? "random" : r.stage.c_str(),
	              kDelays[static_cast<int>(r.delay)], kRotations[static_cast<int>(r.rotation)], r.firstTo, s.listed ? 1 : 0,
	              kPhases[static_cast<int>(s.phase)], s.matches, s.table.score[0], s.table.score[1]);
	std::string out = Head(text) + " seats=" + seatText + " line=" + Ids(s.table.line, ',') + " last=" +
	                  (s.last ? std::to_string(s.last->match) + ":" + kOutcomes[static_cast<int>(s.last->outcome)] + ":" + Ids(s.last->winners, '.') +
	                                (s.last->outcome == Outcome::Failed ? ":" + Escape(s.last->why) : std::string())
	                          : std::string("-")) + " " +
	                  FormatMatch(s.match);
	for (const room::Member& m : s.members) out += " " + FormatMember(m);
	return out;
}

std::optional<State> ParseState(std::string_view line) {
	const auto fields = Body(line, "state");
	// The fixed keys, then one m= per member (the host is always one).
	constexpr std::size_t kFixed = 16;
	if (!fields || fields->size() < kFixed + 1) return std::nullopt;
	const auto& f = *fields;
	State s;
	Rules& r = s.rules;
	std::string_view v[kFixed];
	const char* const keys[kFixed] = {"rev",    "mode",  "rounds",  "timer", "stage", "delay", "rotation", "firstto",
	                                  "listed", "phase", "matches", "score", "seats", "line",  "last",     "match"};
	for (std::size_t i = 0; i < kFixed; ++i)
		if (!Keyed(f[i], keys[i], v[i])) return std::nullopt;
	int mode = 0, delay = 0, rotation = 0, listed = 0, phase = 0;
	if (!Number(v[0], s.revision, 0, 0xFFFFFFFFll) || !Word(v[1], kModes, mode) || !Number(v[2], r.rounds, 0, 99) ||
	    !Number(v[3], r.timer, 0, 999) || !Word(v[5], kDelays, delay) || !Word(v[6], kRotations, rotation) ||
	    !Number(v[7], r.firstTo, 0, 99) || !Number(v[8], listed, 0, 1) || !Word(v[9], kPhases, phase) ||
	    !Number(v[10], s.matches, 0, 0xFFFFFFFFll))
		return std::nullopt;
	r.mode = static_cast<Mode>(mode);
	r.stage = v[4] == "random" ? std::string() : std::string(v[4]);
	r.delay = static_cast<DelayPolicy>(delay);
	r.rotation = static_cast<Rotation>(rotation);
	s.listed = listed != 0;
	s.phase = static_cast<Phase>(phase);
	const auto score = Split(v[11], '-');
	if (score.size() != 2 || !Number(score[0], s.table.score[0], 0, kMaxFirstTo) || !Number(score[1], s.table.score[1], 0, kMaxFirstTo))
		return std::nullopt;
	const auto seats = Split(v[12], ',');
	if (seats.size() != kSeats) return std::nullopt;
	for (int seat = 0; seat < kSeats; ++seat)
		if (seats[seat] != "-" && !Member(seats[seat], s.table.seats[seat])) return std::nullopt;
	if (!ParseIds(v[13], ',', s.table.line)) return std::nullopt;
	if (v[14] != "-") {
		// "<match>:<outcome>:<winners>", and a failed match's reason after them (it has no winners).
		const auto last = Split(v[14], ':');
		Result result;
		int outcome = 0;
		if (last.size() < 3 || !Number(last[0], result.match, 1, 0xFFFFFFFFll) || !Word(last[1], kOutcomes, outcome) ||
		    !ParseIds(last[2], '.', result.winners))
			return std::nullopt;
		result.outcome = static_cast<Outcome>(outcome);
		if (result.outcome == Outcome::Failed) {
			const auto why = last.size() == 4 ? Unescape(last[3]) : std::nullopt;
			if (!why || CleanWhy(*why) != *why || !result.winners.empty()) return std::nullopt;
			result.why = *why;
		} else if (last.size() != 3) {
			return std::nullopt;
		}
		s.last = result;
	}
	if (!ParseMatch(v[15], s.match)) return std::nullopt;
	for (std::size_t i = kFixed; i < f.size(); ++i) {
		room::Member m;
		if (!ParseMember(f[i], m)) return std::nullopt;
		s.members.push_back(m);
	}
	if (s.match) {
		s.match->rules = s.rules;
		// The host froze its machines at the start; a guest rebuilds them from the members' delays, which agree only
		// because the Authority refuses a fighter's SetReady (and SetPick) while it plays. Relaxing that would give
		// GGPO's delay choice another input on the guests than on the host.
		s.match->machines = MachinesOf(s.match->slots, s.members);
	}
	if (!Consistent(s)) return std::nullopt;
	return s;
}

} // namespace sfxt::room::wire
