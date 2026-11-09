// The sidecar's line protocol v2 (BUILD_PLAN §2 I8), carried by EmberNet lines, which arrive in send order per sender:
//   bslots <n> <mask>              at the first System::Update of a GGPO online battle; n = the sender's online-battle
//                                  counter, mask (hex) = its local human slots (0 = spectator)
//   bend <n>                       the sender's battle n is over: clears its bslots
//   sum <seat>.<n> <frame> <sum>   a final checksum; the key is the GGPO host's seat and that host's battle counter
//   bdone <seat>.<n> <frame>       the sender has simulated every frame of that battle (same key) before <frame> under
//                                  GGPO and simulates no more: the battle's result is decided (BattleTeardown.hxx)
//   bcancel <n> <why>              the sender's battle n (as in its bslots) cannot run on GGPO and is cancelled: every
//                                  member ends it and goes back to the lobby (an online battle never runs on the game's
//                                  own netcode); why = seat|plan|member|layout|session (CancelReason)
// Numbers are decimal except the mask and the checksum (lowercase hex; the parser also takes a 0x prefix on the mask).
// A line that is none of these, or one with a bad field or trailing text, parses to std::monostate: other line kinds
// (the room's own) share the channel, so an unknown line is not an error here.
// Header-only and free of Windows and game includes.
#pragma once

#include <charconv>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <variant>

namespace sfxt::net {

// Room seats (BUILD_PLAN I1 and D9: six members, seats 0..5).
constexpr int kMaxSeats = 6;

struct BattleSlotsLine {
	uint32_t battle = 0;
	uint32_t mask = 0;
	bool operator==(const BattleSlotsLine& o) const { return battle == o.battle && mask == o.mask; }
};

struct BattleEndLine {
	uint32_t battle = 0;
	bool operator==(const BattleEndLine& o) const { return battle == o.battle; }
};

// One battle across the room: the GGPO host's seat and that host's own battle counter, so every member names the battle
// the same way whatever its own counter says.
struct SumKey {
	int hostSeat = 0;
	uint32_t battle = 0;
	bool operator==(const SumKey& o) const { return hostSeat == o.hostSeat && battle == o.battle; }
	bool operator!=(const SumKey& o) const { return !(*this == o); }
	bool operator<(const SumKey& o) const { return std::tie(hostSeat, battle) < std::tie(o.hostSeat, o.battle); }
};

struct SumLine {
	SumKey key;
	uint32_t frame = 0;
	uint32_t checksum = 0;
	bool operator==(const SumLine& o) const { return key == o.key && frame == o.frame && checksum == o.checksum; }
};

struct BattleDoneLine {
	SumKey key;
	uint32_t frame = 0;
	bool operator==(const BattleDoneLine& o) const { return key == o.key && frame == o.frame; }
};

// Why an online battle cannot run on GGPO (bcancel's <why>). Each has its wire token (CancelToken).
enum class CancelReason {
	NoSeat,        // seat: this instance has no seat in a room
	PlanInvalid,   // plan: the members' bslots do not make a plan (masks overlap, a slot nobody owns, ...)
	MemberMissing, // member: a fighting member sent no bslots (an older build, or one without rollback)
	NoLayout,      // layout: the plan gives this machine no session (its seat is not in it, ports)
	SessionFailed, // session: GGPO refused to start the session
};
constexpr CancelReason kCancelReasons[] = {CancelReason::NoSeat, CancelReason::PlanInvalid, CancelReason::MemberMissing,
                                           CancelReason::NoLayout, CancelReason::SessionFailed};

inline const char* CancelToken(CancelReason why) {
	switch (why) { // no default: a new reason needs its token (-Wswitch)
	case CancelReason::NoSeat: return "seat";
	case CancelReason::PlanInvalid: return "plan";
	case CancelReason::MemberMissing: return "member";
	case CancelReason::NoLayout: return "layout";
	case CancelReason::SessionFailed: return "session";
	}
	return "?";
}

struct BattleCancelLine {
	uint32_t battle = 0;
	CancelReason why = CancelReason::PlanInvalid;
	bool operator==(const BattleCancelLine& o) const { return battle == o.battle && why == o.why; }
};

using NetLine = std::variant<std::monostate, BattleSlotsLine, BattleEndLine, SumLine, BattleDoneLine, BattleCancelLine>;

inline std::string FormatSumKey(const SumKey& key) {
	char text[24];
	std::snprintf(text, sizeof text, "%d.%u", key.hostSeat, key.battle);
	return text;
}

inline std::string FormatLine(const BattleSlotsLine& line) {
	char text[40];
	std::snprintf(text, sizeof text, "bslots %u %x", line.battle, line.mask);
	return text;
}

inline std::string FormatLine(const BattleEndLine& line) {
	char text[24];
	std::snprintf(text, sizeof text, "bend %u", line.battle);
	return text;
}

inline std::string FormatLine(const SumLine& line) {
	char text[64];
	std::snprintf(text, sizeof text, "sum %s %u %08x", FormatSumKey(line.key).c_str(), line.frame, line.checksum);
	return text;
}

inline std::string FormatLine(const BattleDoneLine& line) {
	char text[48];
	std::snprintf(text, sizeof text, "bdone %s %u", FormatSumKey(line.key).c_str(), line.frame);
	return text;
}

inline std::string FormatLine(const BattleCancelLine& line) {
	char text[40];
	std::snprintf(text, sizeof text, "bcancel %u %s", line.battle, CancelToken(line.why));
	return text;
}

namespace detail {

// Splits off the next space-separated field. Fields are separated by exactly one space, as FormatLine writes them.
inline bool NextField(std::string_view& rest, std::string_view& field) {
	if (rest.empty()) return false;
	const size_t space = rest.find(' ');
	field = rest.substr(0, space);
	rest = space == std::string_view::npos ? std::string_view{} : rest.substr(space + 1);
	return !field.empty();
}

// The whole field as one unsigned number (no sign, no spaces, no overflow).
inline bool ParseU32(std::string_view field, uint32_t& value, int base = 10) {
	if (field.empty() || field.size() > 10) return false;
	const char* end = field.data() + field.size();
	const auto [at, error] = std::from_chars(field.data(), end, value, base);
	return error == std::errc{} && at == end;
}

inline bool ParseHex(std::string_view field, uint32_t& value, bool allowPrefix) {
	if (allowPrefix && field.size() > 2 && field[0] == '0' && (field[1] == 'x' || field[1] == 'X')) field.remove_prefix(2);
	return field.size() <= 8 && ParseU32(field, value, 16);
}

inline bool ParseSumKey(std::string_view field, SumKey& key) {
	const size_t dot = field.find('.');
	if (dot == std::string_view::npos) return false;
	uint32_t seat = 0;
	if (!ParseU32(field.substr(0, dot), seat) || seat >= static_cast<uint32_t>(kMaxSeats)) return false;
	if (!ParseU32(field.substr(dot + 1), key.battle)) return false;
	key.hostSeat = static_cast<int>(seat);
	return true;
}

} // namespace detail

inline NetLine ParseLine(std::string_view text) {
	std::string_view rest = text, verb, a, b, c;
	// NextField drops one trailing separator with its last field; a line that ends in a space is not one FormatLine wrote.
	if (!text.empty() && text.back() == ' ') return {};
	if (!detail::NextField(rest, verb)) return {};
	if (verb == "bslots") {
		BattleSlotsLine line;
		if (detail::NextField(rest, a) && detail::NextField(rest, b) && rest.empty() && detail::ParseU32(a, line.battle) &&
		    detail::ParseHex(b, line.mask, true))
			return line;
	} else if (verb == "bend") {
		BattleEndLine line;
		if (detail::NextField(rest, a) && rest.empty() && detail::ParseU32(a, line.battle)) return line;
	} else if (verb == "sum") {
		SumLine line;
		if (detail::NextField(rest, a) && detail::NextField(rest, b) && detail::NextField(rest, c) && rest.empty() &&
		    detail::ParseSumKey(a, line.key) && detail::ParseU32(b, line.frame) && detail::ParseHex(c, line.checksum, false))
			return line;
	} else if (verb == "bdone") {
		BattleDoneLine line;
		if (detail::NextField(rest, a) && detail::NextField(rest, b) && rest.empty() && detail::ParseSumKey(a, line.key) &&
		    detail::ParseU32(b, line.frame))
			return line;
	} else if (verb == "bcancel") {
		BattleCancelLine line;
		if (detail::NextField(rest, a) && detail::NextField(rest, b) && rest.empty() && detail::ParseU32(a, line.battle))
			for (CancelReason why : kCancelReasons)
				if (b == CancelToken(why)) {
					line.why = why;
					return line;
				}
	}
	return {};
}

} // namespace sfxt::net
