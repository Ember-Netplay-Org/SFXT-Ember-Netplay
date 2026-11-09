#pragma once
// The room's lines (PIVOT_SF4_STYLE "ROOM"), carried by the bridge's LINE frames (BUILD_PLAN I2 0x30, EmberNet_SendLine
// and _PollLine, I6) in send order per sender. They share the channel with the sidecar's I8 lines, so every one starts
// with "room <version> ". The host is the only writer of the room (RoomModel.hxx); a guest asks, the host broadcasts.
//   guest -> host (seat 0)
//     room 1 hello <fingerprint> <name>          once seated with the host up, and again until the host's state lists
//                                                it: its game data and its name
//     room 1 pick <fighter> <fighter>            its picks, point then partner: "RYU/<costume>/<colour>"
//     room 1 ready 0|1 <delay>                   its ready flag and delay choice (0 Auto, 1..8 frames)
//     room 1 role play|watch                     it stands in the line, or only watches
//     room 1 over <match> side1|side2|draw|abandoned   a match it fought ended so (the first report counts)
//     room 1 over <match> failed <why>           its session could not open, and why (percent-encoded, kMaxWhyBytes)
//   host -> every guest
//     room 1 state <key>=<value> ...             the whole room, after every change (tests/data/room-golden.txt)
//   host -> one guest
//     room <version> refuse version             its lines are not this host's version: it is not let in
// Mixed versions: "room <n> " and "room <n> refuse version" are frozen for every later version. A host answers a guest
// line of another version with its own refuse; a guest that hears a host of another version stops and says so. Neither
// side reads a word of the other's lines beyond that.
// Fields are separated by one space. A name and a fingerprint are percent-encoded (every byte but A-Z a-z 0-9 . _ ~ -),
// so a field never holds a space, a comma or an equals sign.
#include "RoomModel.hxx"

#include <optional>
#include <string>
#include <string_view>
#include <variant>

namespace sfxt::room::wire {

constexpr int kVersion = 1;

struct Hello {
	std::string fingerprint, name;
	bool operator==(const Hello& o) const { return fingerprint == o.fingerprint && name == o.name; }
};
struct PickAsk {
	Pick pick;
	bool operator==(const PickAsk& o) const { return pick == o.pick; }
};
struct ReadyAsk {
	bool ready = false;
	int delay = 0;
	bool operator==(const ReadyAsk& o) const { return ready == o.ready && delay == o.delay; }
};
struct RoleAsk {
	Role role = Role::Play;
	bool operator==(const RoleAsk& o) const { return role == o.role; }
};
struct Over {
	std::uint32_t match = 0;
	Outcome outcome = Outcome::Draw;
	std::string why; // Failed only; Format writes it as CleanWhy keeps it
	bool operator==(const Over& o) const { return match == o.match && outcome == o.outcome && why == o.why; }
};

using Ask = std::variant<std::monostate, Hello, PickAsk, ReadyAsk, RoleAsk, Over>;

// "room <n> ": the version of a room line of any version; nullopt for a line that is not the room's.
std::optional<int> VersionOf(std::string_view line);
// "room <n> refuse version": the refusing host's version.
std::optional<int> RefusalOf(std::string_view line);
std::string FormatRefusal();

std::string Format(const Hello& ask);
std::string Format(const PickAsk& ask);
std::string Format(const ReadyAsk& ask);
std::string Format(const RoleAsk& ask);
std::string Format(const Over& ask);
// A guest's line of this version; monostate for anything else (other versions, the host's lines, bad fields).
Ask ParseAsk(std::string_view line);

std::string FormatState(const State& state);
// The host's state line of this version; nullopt for anything else, or a state that breaks the room's invariants
// (members out of range, seats or line naming no member, invalid rules or picks).
std::optional<State> ParseState(std::string_view line);

// Percent-encoding for names and fingerprints (the header says which bytes pass).
std::string Escape(std::string_view text);
std::optional<std::string> Unescape(std::string_view text);
std::string FormatFighter(const Fighter& fighter);
std::optional<Fighter> ParseFighter(std::string_view text);

} // namespace sfxt::room::wire
