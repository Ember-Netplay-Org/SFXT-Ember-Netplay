// The room's lines (src/sfxt/room/RoomProtocol.cxx): every line kind against its golden text (tests/data/room-golden.txt,
// so a change to the wire shows in review), round trips, strict reading, the frozen envelope and refusal of other
// versions.
#include "room/RoomProtocol.hxx"
#include "test_support.hxx"

#include <fstream>
#include <map>
#include <string>
#include <variant>

using namespace sfxt::room;
using namespace sfxt::room::wire;

namespace {

const char* const kData = "patch=sfxt-1;gameplay=0011;content=2233";

// "<name> <line>" per golden line; '#' starts a comment.
std::map<std::string, std::string> Golden() {
	std::ifstream in(sfxt_test::DataPath("room-golden.txt"));
	CHECK(in.good());
	std::map<std::string, std::string> lines;
	for (std::string line; std::getline(in, line);) {
		if (!line.empty() && line.back() == '\r') line.pop_back();
		if (line.empty() || line[0] == '#') continue;
		const auto space = line.find(' ');
		CHECK(space != std::string::npos);
		lines[line.substr(0, space)] = line.substr(space + 1);
	}
	return lines;
}

void Expect(const std::map<std::string, std::string>& golden, const char* name, const std::string& line) {
	const auto at = golden.find(name);
	if (at == golden.end() || at->second != line) {
		std::fprintf(stderr, "golden %s:\n  want %s\n  got  %s\n", name, at == golden.end() ? "(missing)" : at->second.c_str(), line.c_str());
		std::exit(1);
	}
}

// The states the golden file names: a lobby with a line, a watcher and a member whose data differs; a 1v1 match; a
// 2v2 match after a result.
State Lobby() {
	Authority room("Fra Ccie", kData);
	CHECK(room.Join(1, "Akira", kData) == Refusal::None);
	CHECK(room.Join(2, "Kansai Ryu", kData) == Refusal::None);
	CHECK(room.Join(3, "50%,=off", kData) == Refusal::None);
	CHECK(room.Join(4, "Other", "patch=sfxt-2") == Refusal::None);
	CHECK(room.SetRole(3, Role::Watch) == Refusal::None);
	CHECK(room.SetPick(1, {{"GKI", 1, 9}, {"JRI", 0, 3}}) == Refusal::None);
	CHECK(room.SetReady(1, true, 2) == Refusal::None);
	room.SetListed(true);
	return room.Now();
}

State SinglesMatch() {
	Authority room("Host", kData);
	CHECK(room.Join(1, "Akira", kData) == Refusal::None);
	CHECK(room.Join(2, "Watcher", kData) == Refusal::None);
	Rules rules;
	rules.rounds = 5;
	rules.timer = 0;
	rules.delay = DelayPolicy::Own;
	rules.rotation = Rotation::LoserStays;
	rules.firstTo = 2;
	CHECK(room.SetRules(rules) == Refusal::None);
	CHECK(room.SetReady(0, true, 0) == Refusal::None);
	CHECK(room.SetReady(1, true, 4) == Refusal::None);
	CHECK(room.Start(7).has_value());
	return room.Now();
}

State PairsAfterResult() {
	Authority room("Host", kData);
	for (int id = 1; id <= 4; ++id) CHECK(room.Join(id, "P" + std::to_string(id), kData) == Refusal::None);
	Rules rules;
	rules.mode = Mode::Pairs;
	rules.stage = "ELV";
	rules.delay = DelayPolicy::Shared;
	rules.rotation = Rotation::BothRotate;
	CHECK(room.SetRules(rules) == Refusal::None);
	CHECK(room.SetPick(2, {{"CMY", 0, 1}, {"GUY", 0, 0}}) == Refusal::None);
	CHECK(room.SetPick(3, {{"NIN", 1, 0}, {"KIN", 0, 0}}) == Refusal::None);
	for (int id = 0; id <= 3; ++id) CHECK(room.SetReady(id, true, 0) == Refusal::None);
	const auto first = room.Start(0);
	CHECK(room.Report(1, first->id, Outcome::Side2) == Refusal::None);
	for (const int id : room.Now().table.seats) CHECK(room.SetReady(id, true, 1) == Refusal::None);
	CHECK(room.Start(0).has_value());
	return room.Now();
}

// A 1v1 match whose session could not open: back in the lobby, with the reason.
State Failed() {
	Authority room("Host", kData);
	CHECK(room.Join(1, "Akira", kData) == Refusal::None);
	CHECK(room.SetReady(0, true, 0) == Refusal::None);
	CHECK(room.SetReady(1, true, 0) == Refusal::None);
	CHECK(room.Report(1, room.Start(0)->id, Outcome::Failed, "no route: 50%") == Refusal::None);
	return room.Now();
}

void Same(const State& a, const State& b) {
	CHECK_EQ(FormatState(a), FormatState(b));
	CHECK(a.match.has_value() == b.match.has_value());
	if (a.match) {
		CHECK(a.match->machines == b.match->machines);
		CHECK(a.match->rules == b.match->rules);
	}
}

void States(const std::map<std::string, std::string>& golden) {
	const State lobby = Lobby(), singles = SinglesMatch(), pairs = PairsAfterResult(), failed = Failed();
	Expect(golden, "state-lobby", FormatState(lobby));
	Expect(golden, "state-singles-match", FormatState(singles));
	Expect(golden, "state-pairs-match", FormatState(pairs));
	Expect(golden, "state-failed", FormatState(failed));
	CHECK(ParseState(FormatState(failed))->last == failed.last);
	for (const State* s : {&lobby, &singles, &pairs, &failed}) {
		const auto back = ParseState(FormatState(*s));
		CHECK(back.has_value());
		Same(*back, *s);
	}
	// The names come back as they were, through the escapes.
	const State names = *ParseState(FormatState(lobby));
	CHECK_EQ(names.Find(3)->name, std::string("50%,=off"));
	CHECK_EQ(names.Find(2)->name, std::string("Kansai Ryu"));
	// The parsed match is what the host started: machines by lowest slot with the members' delay choices.
	const Match m = *ParseState(FormatState(singles))->match;
	CHECK_EQ(m.machines.size(), std::size_t(2));
	CHECK(m.machines[1] == (Machine{1, 0xC, 4}));
	CHECK(m.Watches(2));
	// BETA2-UI: a host that steps out while it fights is a seated watcher until the match is over; the room's version-1
	// state carries that as it is (no new line, no version bump), and a guest's copy keeps it.
	Authority room("Host", kData);
	CHECK(room.Join(1, "Akira", kData) == Refusal::None);
	CHECK(room.SetReady(0, true, 0) == Refusal::None);
	CHECK(room.SetReady(1, true, 0) == Refusal::None);
	CHECK(room.Start(1).has_value());
	CHECK(room.SetRole(kHostId, Role::Watch) == Refusal::None);
	const auto stepping = ParseState(FormatState(room.Now()));
	CHECK(stepping.has_value());
	Same(*stepping, room.Now());
	CHECK(stepping->Find(kHostId)->role == Role::Watch && stepping->SeatOf(kHostId) == 0 && stepping->match->Fights(kHostId));
}

void Asks(const std::map<std::string, std::string>& golden) {
	const Hello hello{kData, "Fra Ccie"};
	const PickAsk pick{{{"RYU", 1, 2}, {"KEN", 0, 9}}};
	const ReadyAsk ready{true, 3};
	const RoleAsk role{Role::Watch};
	const Over over{12, Outcome::Abandoned};
	const Over failed{12, Outcome::Failed, "no route: 50%"};
	Expect(golden, "hello", Format(hello));
	Expect(golden, "pick", Format(pick));
	Expect(golden, "ready", Format(ready));
	Expect(golden, "role", Format(role));
	Expect(golden, "over", Format(over));
	Expect(golden, "over-failed", Format(failed));
	Expect(golden, "refuse", FormatRefusal());
	CHECK(std::get<Hello>(ParseAsk(Format(hello))) == hello);
	CHECK(std::get<PickAsk>(ParseAsk(Format(pick))) == pick);
	CHECK(std::get<ReadyAsk>(ParseAsk(Format(ready))) == ready);
	CHECK(std::get<RoleAsk>(ParseAsk(Format(role))) == role);
	CHECK(std::get<Over>(ParseAsk(Format(over))) == over);
	CHECK(std::get<Over>(ParseAsk(Format(failed))) == failed);
	// A failed report always carries a reason, as the room keeps it.
	const Over unexplained = std::get<Over>(ParseAsk(Format(Over{3, Outcome::Failed, ""})));
	CHECK_EQ(unexplained.why, std::string("the session did not open"));
	for (const Outcome o : {Outcome::Side1, Outcome::Side2, Outcome::Draw})
		CHECK(std::get<Over>(ParseAsk(Format(Over{1, o}))).outcome == o);
}

void Strict() {
	const auto none = [](const char* line) { return std::holds_alternative<std::monostate>(ParseAsk(line)); };
	CHECK(none(""));
	CHECK(none("bslots 1 3"));           // the sidecar's I8 lines share the channel
	CHECK(none("room 1 ready 1"));        // a field missing
	CHECK(none("room 1 ready 1 3 x"));    // one too many
	CHECK(none("room 1 ready 1 9"));      // past kMaxDelay
	CHECK(none("room 1 ready 2 0"));
	CHECK(none("room 1 ready  1 0"));     // two spaces
	CHECK(none("room 1 ready 1 0 "));     // a trailing space
	CHECK(none("room 1 ready +1 0"));
	CHECK(none("room 1 pick RYU/0/0"));
	CHECK(none("room 1 pick RYU/0/0 KEN/2/0")); // costume out of range
	CHECK(none("room 1 pick ryu/0/0 KEN/0/0"));
	CHECK(none("room 1 pick RYU/0 KEN/0/0"));
	CHECK(none("room 1 role spectate"));
	CHECK(none("room 1 over 0 side1"));   // match ids start at 1
	CHECK(none("room 1 over 1 side3"));
	CHECK(none("room 1 over 1 failed"));       // a failed match says why
	CHECK(none("room 1 over 1 draw why"));     // and only a failed one
	CHECK(none("room 1 over 1 failed %01"));   // printable only
	CHECK(none("room 1 over 1 failed %20x"));  // as CleanWhy keeps it: no spaces around it
	CHECK(none(("room 1 over 1 failed " + std::string(kMaxWhyBytes + 1, 'x')).c_str()));
	CHECK(none("room 1 hello a%2 name")); // a cut escape
	CHECK(none("room 1 hello a%zz name"));
	CHECK(none("room 1 hello a,b name")); // a comma is always escaped
	CHECK(none("room 2 ready 1 0"));      // another version's
	CHECK(none("room 1 state rev=1"));    // the host's line, not a guest's ask
	CHECK(none("rooms 1 ready 1 0"));
	// States: a field out of place, a missing member, an inconsistent room.
	const std::string good = FormatState(Authority("Host", kData).Now());
	CHECK(ParseState(good).has_value());
	CHECK(!ParseState(good + " "));
	CHECK(!ParseState(good.substr(0, good.rfind(" m="))));                          // no member at all
	CHECK(!ParseState(good + " m=0,play,ok,0,0,0,0,0,RYU/0/0,KEN/0/0,Again"));     // one id twice
	CHECK(!ParseState(good + " m=6,play,ok,0,0,0,0,0,RYU/0/0,KEN/0/0,Seventh"));
	std::string seats = good;
	seats.replace(seats.find("seats=0,-"), 9, "seats=3,-"); // a seat names no member
	CHECK(!ParseState(seats));
	std::string phase = good;
	phase.replace(phase.find("phase=lobby"), 11, "phase=playing"); // playing with no match
	CHECK(!ParseState(phase));
	std::string rounds = good;
	rounds.replace(rounds.find("rounds=3"), 8, "rounds=2"); // not an offered round count
	CHECK(!ParseState(rounds));
	std::string order = good;
	order.replace(order.find("rev="), 4, "rew="); // keys in their places only
	CHECK(!ParseState(order));
	const std::string lost = FormatState(Failed());
	const auto lastAt = lost.find("last=");
	const auto lastEnd = lost.find(' ', lastAt);
	for (const char* last : {"last=1:failed:-", "last=1:failed:1:why", "last=1:side1:0:why", "last=1:failed:-:"}) {
		std::string bad = lost;
		bad.replace(lastAt, lastEnd - lastAt, last);
		CHECK(!ParseState(bad));
	}
	std::string version = good;
	version.replace(0, 6, "room 2");
	CHECK(!ParseState(version));
}

void Envelope() {
	CHECK(VersionOf("room 1 hello x y") == 1);
	CHECK(VersionOf("room 7 anything at all") == 7);
	CHECK(!VersionOf("room x hello"));
	CHECK(!VersionOf("room 1"));
	CHECK(!VersionOf("sum 0.1 10 0000abcd"));
	CHECK(!VersionOf("room 0 hello"));
	CHECK(RefusalOf(FormatRefusal()) == kVersion);
	CHECK(RefusalOf("room 9 refuse version") == 9);
	CHECK(!RefusalOf("room 9 refuse version now"));
	CHECK(!RefusalOf("room 9 refuse full"));
}

void Escapes() {
	CHECK_EQ(Escape("Ryu main_1.~-"), std::string("Ryu%20main_1.~-"));
	CHECK_EQ(Escape("a=b,c;d%"), std::string("a%3Db%2Cc%3Bd%25"));
	CHECK_EQ(std::string(*Unescape("Ryu%20main")), std::string("Ryu main"));
	CHECK(!Unescape("%2"));
	CHECK(!Unescape("%2g"));
	CHECK(!Unescape("%2c")); // upper-case digits only, as Escape writes them
	CHECK(!Unescape("a b"));
	CHECK_EQ(FormatFighter({"GKI", 1, 9}), std::string("GKI/1/9"));
	CHECK(ParseFighter("GKI/1/9") == (Fighter{"GKI", 1, 9}));
	CHECK(!ParseFighter("GKI/1/10"));
	CHECK(!ParseFighter("GKI/1/9/0"));
}

} // namespace

int main() {
	const auto golden = Golden();
	States(golden);
	Asks(golden);
	Strict();
	Envelope();
	Escapes();
	std::puts("room protocol: ok");
	return 0;
}
