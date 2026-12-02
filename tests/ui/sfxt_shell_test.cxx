// SFxT's own screens (src/sfxt/ui/shell, SFXT-SHELL) on made-up rooms, without an ImGui frame: Online play's gating, the
// room board (2 members in the lobby, a 1v1 line of 4, 2v2 teams), the stage chips from fed facts across a match and its
// result, the match strip, the blockers and their order, the public room cards, Join's plain words, and the screens'
// rows and their steps.
#include "ui/shell/Screens.hxx"
#include "test_support.hxx"

#include <cmath>
#include <cstring>
#include <initializer_list>
#include <string>
#include <vector>

using namespace sfxt;
using namespace sfxt::shell;
using sf4e::ui::MenuEntry;

namespace {

const char* const kVersion = "1-0badf00d";
const char* const kCode = "7K3M0X1RT9PZ";
const char* const kNames[] = {"FRaccie", "Akira", "Kazuya", "Chun-Li", "Ryu", "Ken"};

EmberNetMember Member(int seat, int rttMs) {
	EmberNetMember m{};
	m.seat = seat;
	m.gen = 1;
	m.up = 1;
	m.rttMs = rttMs;
	strncpy_s(m.name, kNames[seat], _TRUNCATE);
	return m;
}

// The bridge with seats 0..count-1 up, this machine on `self`: Akira at 40 ms (good), the others at 120 ms (fair).
native::Inputs Bridge(int self, int count) {
	native::Inputs in;
	in.version = kVersion;
	in.ticket = kCode;
	in.netStatus = "connected";
	for (int seat = 0; seat < count; ++seat) in.members.push_back(Member(seat, seat == 1 ? 40 : 120));
	if (self >= 0 && self < count) {
		in.seated = true;
		in.self = in.members[self];
	}
	return in;
}

// The sidecar's NetStatus saying `fault`, as RoomLink reads it (its words and its fault).
void Say(native::Inputs& in, native::NetFault fault) {
	in.netStatus = native::NetFaultWords(fault);
	in.netFault = native::NetFaultOf(in.netStatus);
	CHECK(in.netFault == fault);
}

// The native room's view on this machine: the host's (seat 0), or a guest's that joined by the code.
ui::NativeRoomView View(int self, const native::Inputs& in) {
	const native::Room life = self == room::kHostId ? native::Room(native::Origin::Host) : native::Room(native::Origin::Join, kCode);
	return life.View(in);
}

// The host's room with `count` members on the host's game data, each a team of its own.
room::Authority Members(int count, room::Mode mode = room::Mode::Singles) {
	room::Authority a(kNames[0], kVersion);
	for (int id = 1; id < count; ++id) CHECK(a.Join(id, kNames[id], kVersion) == room::Refusal::None);
	const char* const points[] = {"RYU", "KAZ", "GKI", "NIN", "CDY", "BOB"};
	for (int id = 0; id < count; ++id) CHECK(a.SetPick(id, {{points[id], 0, 0}, {"ZGF", 0, 0}}) == room::Refusal::None);
	if (mode == room::Mode::Pairs) {
		room::Rules rules = a.Now().rules;
		rules.mode = mode;
		CHECK(a.SetRules(rules) == room::Refusal::None);
	}
	return a;
}

StageFacts InLobby(std::initializer_list<int> here) {
	StageFacts f;
	for (int id : here) f.inLobby[id] = true;
	return f;
}

const MemberRow& MemberAt(const Board& b, int id) {
	for (const MemberRow& m : b.members)
		if (m.id == id) return m;
	std::fprintf(stderr, "no member %d on the board\n", id);
	std::exit(1);
}

const MenuEntry* Find(const std::vector<MenuEntry>& rows, const std::string& id) {
	for (const MenuEntry& e : rows)
		if (e.id == id) return &e;
	return nullptr;
}

std::vector<std::string> Ids(const std::vector<MenuEntry>& rows) {
	std::vector<std::string> ids;
	for (const MenuEntry& e : rows) ids.push_back(e.id);
	return ids;
}

std::vector<BlockerKind> Kinds(const Board& b) {
	std::vector<BlockerKind> kinds;
	for (const Banner& banner : b.banners) kinds.push_back(banner.kind);
	return kinds;
}

bool Has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

// 1. Online play: Create, Join and Public rooms wait for the first start; Settings never does.
void OnlineEntryGating() {
	native::Inputs in = Bridge(-1, 0);
	CHECK(EntryBlocker(in).empty());
	for (const MenuEntry& e : OnlineRows(in)) CHECK(e.enabled);
	CHECK(Ids(OnlineRows(in)) == (std::vector<std::string>{kCreate, kJoin, kPublic, kSettings}));
	in.blocked = firststart::kNoSave;
	CHECK_EQ(EntryBlocker(in), std::string(firststart::kNoSave));
	const auto rows = OnlineRows(in);
	CHECK(!Find(rows, kCreate)->enabled && !Find(rows, kJoin)->enabled && !Find(rows, kPublic)->enabled);
	CHECK(Find(rows, kSettings)->enabled);
	CHECK_EQ(Find(rows, kJoin)->detail, std::string(firststart::kNoSave));
	// In a room: Your room leads back to it, and a second room waits for Leave.
	const auto inRoom = OnlineRows(Bridge(0, 2), true);
	CHECK_EQ(inRoom.front().id, std::string(kRoom));
	CHECK(!Find(inRoom, kCreate)->enabled && Find(inRoom, kSettings)->enabled);
}

// 2. Two members in the lobby: the host on the lobby screen, Akira still on the way there.
void TwoInTheLobby() {
	room::Authority a = Members(2);
	const native::Inputs in = Bridge(0, 2);
	const Board b = BuildBoard(a.Now(), 0, View(0, in), in, InLobby({0}));
	CHECK_EQ(b.members.size(), std::size_t{2});
	CHECK(MemberAt(b, 0).self && MemberAt(b, 0).host && !MemberAt(b, 1).self);
	CHECK(*MemberAt(b, 0).stage == Stage::InLobby);
	CHECK(*MemberAt(b, 1).stage == Stage::JoiningLobby);
	CHECK(b.isHost && b.selfIn && !b.selfReady);
	CHECK_EQ(b.code, std::string(kCode));
	CHECK_EQ(DelayWord(b.selfDelay), std::string("Auto"));
	CHECK_EQ(MemberAt(b, 0).seat, 0);
	CHECK_EQ(MemberAt(b, 1).seat, 1);
	// Pings as the bridge measures them, none for this machine.
	CHECK(MemberAt(b, 1).ping == ui::PingBand::Good && MemberAt(b, 1).rttMs == 40);
	CHECK(MemberAt(b, 0).ping == ui::PingBand::None);
	CHECK(b.banners.empty());
	CHECK(b.line.empty() && !b.strip.running);
	CHECK(b.startBlocker == room::Refusal::NotReady);
	CHECK(a.SetReady(0, true, 2) == room::Refusal::None);
	const Board ready = BuildBoard(a.Now(), 0, View(0, in), in, InLobby({0}));
	CHECK(ready.selfReady && ready.selfDelay == 2);
	CHECK_EQ(DelayWord(2), std::string("2 f"));
	CHECK(StageWord(Stage::InLobby) == std::string("in lobby") && StageWord(Stage::JoiningLobby) == std::string("joining lobby"));
}

// 3. The stage chips from fed facts, across a match and its result.
void StagesAcrossAMatch() {
	room::Authority a = Members(3);
	CHECK(a.SetReady(0, true, 0) == room::Refusal::None);
	CHECK(a.SetReady(1, true, 0) == room::Refusal::None);
	const auto match = a.Start(7);
	CHECK(match.has_value());
	const native::Inputs in = Bridge(2, 3);
	// The fighters left the lobby for select; the one in the line watches from the lobby.
	StageFacts f = InLobby({2});
	Board b = BuildBoard(a.Now(), 2, View(2, in), in, f);
	CHECK(*MemberAt(b, 0).stage == Stage::InSelect);
	CHECK(*MemberAt(b, 1).stage == Stage::InSelect);
	CHECK(*MemberAt(b, 2).stage == Stage::Watching);
	f.battleLive = true;
	b = BuildBoard(a.Now(), 2, View(2, in), in, f);
	CHECK(*MemberAt(b, 0).stage == Stage::Fighting && *MemberAt(b, 1).stage == Stage::Fighting);
	CHECK(StageTone(Stage::Fighting) == Tone::Success && StageTone(Stage::InSelect) == Tone::Pending);
	// A fighter still on the lobby screen reads in lobby, the match or not.
	f.inLobby[0] = true;
	CHECK(*MemberAt(BuildBoard(a.Now(), 2, View(2, in), in, f), 0).stage == Stage::InLobby);
	// Akira wins (winner stays): the player walks back through the result, Akira is in the lobby, Kazuya sits down.
	CHECK(a.Report(0, match->id, room::Outcome::Side2) == room::Refusal::None);
	f = InLobby({1, 2});
	b = BuildBoard(a.Now(), 2, View(2, in), in, f);
	CHECK(b.phase == room::Phase::Lobby);
	CHECK(*MemberAt(b, 0).stage == Stage::Result);
	CHECK(*MemberAt(b, 1).stage == Stage::InLobby);
	CHECK(*MemberAt(b, 2).stage == Stage::InLobby);
	CHECK_EQ(MemberAt(b, 2).seat, 0);
	CHECK_EQ(MemberAt(b, 0).place, 0);
	// A member on other game data is in no flow: no chip.
	CHECK(a.Join(3, kNames[3], "1-feedface") == room::Refusal::None);
	CHECK(!MemberAt(BuildBoard(a.Now(), 2, View(2, Bridge(2, 4)), Bridge(2, 4), f), 3).stage.has_value());
}

// 4. Four at a 1v1 table: two seated, the line in order, each one's place.
void FourInALine() {
	room::Authority a = Members(4);
	const native::Inputs in = Bridge(3, 4);
	const Board b = BuildBoard(a.Now(), 3, View(3, in), in, InLobby({0, 1, 2, 3}));
	CHECK_EQ(b.line.size(), std::size_t{2});
	CHECK(b.line[0].id == a.Now().table.line[0] && b.line[1].id == a.Now().table.line[1]);
	CHECK(b.line[0].id == 2 && b.line[0].name == "Kazuya" && b.line[0].place == 0);
	CHECK(b.line[1].id == 3 && b.line[1].place == 1);
	CHECK_EQ(PlaceText(0), std::string("You play next"));
	CHECK_EQ(PlaceText(1), std::string("You are 2nd in line"));
	CHECK_EQ(PlaceText(2), std::string("You are 3rd in line"));
	CHECK_EQ(PlaceText(3), std::string("You are 4th in line"));
	CHECK_EQ(PlaceText(10), std::string("You are 11th in line"));
	CHECK_EQ(b.selfPlaceLine, std::string("You are 2nd in line"));
	CHECK(BuildBoard(a.Now(), 2, View(2, in), in, {}).selfPlaceLine == "You play next");
	CHECK(BuildBoard(a.Now(), 0, View(0, Bridge(0, 4)), Bridge(0, 4), {}).selfPlaceLine.empty());
	CHECK(MemberAt(b, 3).seat == -1 && MemberAt(b, 3).place == 1);
	CHECK(b.teams[0].members[0] == room::kNoMember);
}

// 5. Four humans at a 2v2 table: P1 and P3 against P2 and P4, with the Form Team progress.
void TwoVersusTwo() {
	room::Authority a = Members(4, room::Mode::Pairs);
	const native::Inputs in = Bridge(0, 4);
	StageFacts f = InLobby({0, 1, 2, 3});
	f.formTeam = FormTeam::Asked;
	const Board b = BuildBoard(a.Now(), 0, View(0, in), in, f);
	CHECK(b.rules.mode == room::Mode::Pairs);
	CHECK(b.teams[0].members[0] == 0 && b.teams[0].members[1] == 2);
	CHECK(b.teams[1].members[0] == 1 && b.teams[1].members[1] == 3);
	CHECK(b.teams[0].progress == FormTeam::Asked && b.teams[1].progress == FormTeam::Asked);
	CHECK(b.line.empty());
	CHECK_EQ(std::string(FormTeamWord(FormTeam::Asked)), std::string("Form Team asked"));
	CHECK(std::strlen(FormTeamWord(FormTeam::None)) == 0);
}

// 6. The match strip: who fights whom, the set's score, and "watching live" on a watcher's machine.
void TheMatchStrip() {
	room::Authority a = Members(3);
	room::Rules rules = a.Now().rules;
	rules.firstTo = 2;
	CHECK(a.SetRules(rules) == room::Refusal::None);
	CHECK(!BuildBoard(a.Now(), 0, View(0, Bridge(0, 3)), Bridge(0, 3), {}).strip.running);
	const auto play = [&] {
		CHECK(a.SetReady(0, true, 0) == room::Refusal::None);
		CHECK(a.SetReady(1, true, 0) == room::Refusal::None);
		const auto match = a.Start(1);
		CHECK(match.has_value());
		return match->id;
	};
	const std::uint32_t first = play();
	CHECK(a.Report(0, first, room::Outcome::Side1) == room::Refusal::None);
	const std::uint32_t second = play();
	const native::Inputs watcher = Bridge(2, 3);
	const Board b = BuildBoard(a.Now(), 2, View(2, watcher), watcher, {});
	CHECK(b.strip.running && b.strip.id == second);
	CHECK_EQ(b.strip.side1, std::string("FRaccie"));
	CHECK_EQ(b.strip.side2, std::string("Akira"));
	CHECK(b.strip.score[0] == 1 && b.strip.score[1] == 0);
	CHECK(b.strip.watchingHere);
	const native::Inputs fighter = Bridge(0, 3);
	const Board mine = BuildBoard(a.Now(), 0, View(0, fighter), fighter, {});
	CHECK(!mine.strip.watchingHere && mine.selfFights);
	// 2v2: each side's two fighters by name.
	room::Authority pairs = Members(4, room::Mode::Pairs);
	for (int id = 0; id < 4; ++id) CHECK(pairs.SetReady(id, true, 0) == room::Refusal::None);
	CHECK(pairs.Start(3).has_value());
	const Board teams = BuildBoard(pairs.Now(), 0, View(0, Bridge(0, 4)), Bridge(0, 4), {});
	CHECK_EQ(teams.strip.side1, std::string("FRaccie & Kazuya"));
	CHECK_EQ(teams.strip.side2, std::string("Akira & Chun-Li"));
}

// 7. The blockers as banners, worst first.
void Blockers() {
	// No save yet: the first start's words, pending; any other block (expiry) is an error.
	room::Authority two = Members(2);
	native::Inputs in = Bridge(0, 2);
	in.blocked = firststart::kNoSave;
	Board b = BuildBoard(two.Now(), 0, View(0, in), in, {});
	CHECK(Kinds(b) == (std::vector<BlockerKind>{BlockerKind::NoSave}));
	CHECK(b.banners[0].tone == Tone::Pending && b.banners[0].text == firststart::kNoSave);
	in.blocked = "This build of SFxT Ember expired: update it.";
	b = BuildBoard(two.Now(), 0, View(0, in), in, {});
	CHECK(Kinds(b) == (std::vector<BlockerKind>{BlockerKind::Expired}));
	CHECK(b.banners[0].tone == Tone::Error && b.banners[0].text == in.blocked);
	// An outdated release (Complete PC Fix v1.1): its own kind, with the owner's words; no update, no block.
	CHECK(native::DataBlock("").empty());
	in.dataUpdate = "This game is Complete PC Fix v1.1: update it to v1.2";
	in.blocked = native::DataBlock(in.dataUpdate);
	CHECK_EQ(in.blocked, std::string("This game is Complete PC Fix v1.1: update it to v1.2. Online rooms are closed to it until then; "
	                                 "it still plays offline."));
	b = BuildBoard(two.Now(), 0, View(0, in), in, {});
	CHECK(Kinds(b) == (std::vector<BlockerKind>{BlockerKind::GameData}));
	CHECK(b.banners[0].tone == Tone::Error && b.banners[0].text == in.blocked);
	in.blocked = "This build of SFxT Ember expired: update it."; // expiry wins over the data in Inputs; still Expired here
	b = BuildBoard(two.Now(), 0, View(0, in), in, {});
	CHECK(Kinds(b) == (std::vector<BlockerKind>{BlockerKind::Expired}));
	in.dataUpdate.clear();

	// The bridge gone from a room with others in it: with the Defender fix when its exe was not found.
	in = Bridge(-1, 0);
	Say(in, native::NetFault::NoBridge);
	b = BuildBoard(two.Now(), 0, View(0, in), in, {});
	CHECK(Kinds(b) == (std::vector<BlockerKind>{BlockerKind::BridgeGone}));
	CHECK(Has(b.banners[0].text, kDefenderFix) && b.banners[0].tone == Tone::Error);
	in.netStatus = "idle";
	in.netFault = native::NetFault::None;
	b = BuildBoard(two.Now(), 0, View(0, in), in, {});
	CHECK(Kinds(b) == (std::vector<BlockerKind>{BlockerKind::BridgeGone}));
	CHECK(!Has(b.banners[0].text, "Defender"));
	// A host alone whose bridge is still starting is not gone.
	const room::Authority alone = Members(1);
	CHECK(BuildBoard(alone.Now(), 0, View(0, in), in, {}).banners.empty());

	// Everything at once, in order: expiry, the server's warning, a member on other game data (named), the bridge
	// gone, this machine's match on its way to the game's lobby, a problem.
	room::Authority a = Members(3);
	CHECK(a.Join(3, "Ryu", "1-feedface") == room::Refusal::None);
	CHECK(a.SetReady(0, true, 0) == room::Refusal::None);
	CHECK(a.SetReady(1, true, 0) == room::Refusal::None);
	CHECK(a.Start(5).has_value());
	in = Bridge(-1, 0);
	Say(in, native::NetFault::NoBridge);
	in.blocked = "This build of SFxT Ember expired: update it.";
	in.warning = "Our server no longer serves this build.";
	StageFacts f;
	f.problem = "Match 1 failed: no battle came within 4 minutes. Ready again to retry.";
	b = BuildBoard(a.Now(), 0, View(0, in), in, f);
	CHECK(Kinds(b) == (std::vector<BlockerKind>{BlockerKind::Expired, BlockerKind::Warning, BlockerKind::Fingerprint, BlockerKind::BridgeGone,
	                                            BlockerKind::Handoff, BlockerKind::Problem}));
	CHECK(Has(b.banners[2].text, "Ryu") && b.banners[2].tone == Tone::Error);
	CHECK_EQ(b.banners[4].text, std::string("Entering the game's online lobby\xE2\x80\xA6"));
	CHECK(b.banners[4].tone == Tone::Neutral);
	CHECK(b.banners[5].text == f.problem && b.banners[5].tone == Tone::Error);
	CHECK(b.banners[1].tone == Tone::Pending);
	// The way there as the flow says it; none once the battle is live; the room's end goes first.
	f.progress = "Joining the host's game lobby...";
	b = BuildBoard(a.Now(), 0, View(0, in), in, f);
	CHECK_EQ(b.banners[4].text, f.progress);
	f.battleLive = true;
	CHECK(Kinds(BuildBoard(a.Now(), 0, View(0, in), in, f)).size() == 5);
	f.closed = "the host left";
	b = BuildBoard(a.Now(), 0, View(0, in), in, f);
	CHECK(b.banners[0].kind == BlockerKind::Closed && Has(b.banners[0].text, "the host left"));
	// A watcher's machine hands nothing over: only the member on other game data is said.
	const std::vector<Banner> watcher = BannersOf(&a.Now(), 2, Bridge(2, 3), {});
	CHECK(watcher.size() == 1 && watcher[0].kind == BlockerKind::Fingerprint);

	// A room whose host sent no state: its members from the bridge, no stage, the same banners.
	const native::Inputs silent = Bridge(1, 2);
	const Board presence = PresenceBoard(View(1, silent), silent, {});
	CHECK_EQ(presence.members.size(), std::size_t{2});
	CHECK(!presence.members[0].stage && presence.members[0].host && presence.members[1].self);
	CHECK(presence.banners.empty());
}

// 8. The public list's cards: the lab's four rooms, one of an old build locked with the update-both words.
void PublicRoomCards() {
	const std::vector<ui::ListedRoom> rooms = {{"QW3R7Y9P0ZXC", "Akira", kVersion, 3, 6}, {"5HB2K8M1QZ0A", "Kazuya", kVersion, 1, 6},
	                                           {"Z9X8C7V6B5N4", "Chun-Li", kVersion, 6, 6}, {"P0O9I8U7Y6T5", "Old build", "0-feedface", 2, 6}};
	const std::string general = native::DataAdvice("Complete PC Fix v1.2", "");
	const std::vector<RoomCard> cards = BuildRoomCards(rooms, kVersion, general);
	CHECK_EQ(cards.size(), std::size_t{4});
	int joinable = 0;
	for (const RoomCard& c : cards) joinable += c.joinable;
	CHECK_EQ(joinable, 3);
	CHECK(!cards[3].joinable);
	CHECK(Has(cards[3].lockNote, "0-feedface") && Has(cards[3].lockNote, kVersion) && Has(cards[3].lockNote, "update both"));
	// B169: the same room protocol on other game data names the data, not an Ember update; this game's own cause when known.
	const std::vector<ui::ListedRoom> other = {{"QW3R7Y9P0ZXC", "Akira", "1-2b01bf9c", 3, 6}};
	const std::string generalNote = BuildRoomCards(other, kVersion, general)[0].lockNote;
	CHECK_EQ(generalNote, std::string("Different game data or Ember settings (game version, files, voice language or guest characters): everyone needs "
	                                    "Complete PC Fix v1.2 and the same Ember."));
	const std::string localNote =
		BuildRoomCards(other, kVersion, native::DataAdvice("Complete PC Fix v1.2", "This game is Complete PC Fix v1.1: update it to v1.2"))[0].lockNote;
	CHECK_EQ(localNote, std::string("This game is Complete PC Fix v1.1: update it to v1.2."));
	CHECK(Has(native::DataAdvice("", ""), "the same game data"));
	CHECK(cards[2].full && cards[2].joinable && !cards[0].full);
	CHECK(cards[0].players == 3 && cards[0].capacity == 6 && cards[0].name == "Akira");
	const auto rows = PublicRoomRows(cards, false);
	CHECK(Ids(rows) == (std::vector<std::string>{"room-QW3R7Y9P0ZXC", "room-5HB2K8M1QZ0A", "room-Z9X8C7V6B5N4", "room-P0O9I8U7Y6T5", "refresh"}));
	CHECK(Find(rows, "room-QW3R7Y9P0ZXC")->enabled && Find(rows, "room-QW3R7Y9P0ZXC")->value == "3/6");
	CHECK(!Find(rows, "room-P0O9I8U7Y6T5")->enabled && Has(Find(rows, "room-P0O9I8U7Y6T5")->detail, "update both"));
	CHECK(!Find(PublicRoomRows(cards, true), "refresh")->enabled);
	CHECK(!Find(PublicRoomRows(cards, false, false), "room-QW3R7Y9P0ZXC")->enabled);
}

// 9. Join's line: the bridge's failures in plain words, the room's end, else the connect line as it goes.
void JoinLines() {
	native::Inputs in;
	Say(in, native::NetFault::NoBridge);
	JoinLine line = JoinStatus(in, {});
	CHECK(line.tone == Tone::Error && Has(line.text, kDefenderFix));
	Say(in, native::NetFault::OldBridge);
	line = JoinStatus(in, {});
	CHECK(line.tone == Tone::Error && Has(line.text, "too old") && Has(line.text, "same SFxT Ember"));
	Say(in, native::NetFault::UnknownCode);
	line = JoinStatus(in, {});
	CHECK(line.tone == Tone::Error && Has(line.text, "No room has that code"));
	Say(in, native::NetFault::NotACode);
	CHECK(Has(JoinStatus(in, {}).text, "No room has that code"));
	Say(in, native::NetFault::CodeBusy);
	line = JoinStatus(in, {});
	CHECK(line.tone == Tone::Error && line.text == "The room code service is busy, try again in a minute.");
	Say(in, native::NetFault::CodeUnreachable);
	CHECK(JoinStatus(in, {}).tone == Tone::Error);
	// B165: nobody answered at the code (the bridge's JOIN-ERROR): a closed room, not an old bridge.
	Say(in, native::NetFault::HostUnreachable);
	line = JoinStatus(in, {});
	CHECK(line.tone == Tone::Error && line.text == "The room is closed or its host went offline: ask for a fresh code.");
	CHECK(!Has(line.text, "too old"));
	Say(in, native::NetFault::BridgeStopped);
	line = JoinStatus(in, {});
	CHECK(line.tone == Tone::Error && Has(line.text, "stopped before it reached the room") && !Has(line.text, "too old"));
	// A status that says more after a fault's words is that fault; any other status is none.
	CHECK(native::NetFaultOf(std::string(native::NetFaultWords(native::NetFault::CodeUnreachable)) + " (relay.example)") ==
	      native::NetFault::CodeUnreachable);
	CHECK(native::NetFaultOf("connected") == native::NetFault::None && native::NetFaultOf("") == native::NetFault::None);
	CHECK(native::NetFaultOf("room open") == native::NetFault::None && native::NetFaultOf("synchronizing...") == native::NetFault::None);
	in.netStatus = "connected";
	in.netFault = native::NetFault::None;
	line = JoinStatus(in, "the host runs room version 3, this game 4: update both to the same Ember");
	CHECK(line.tone == Tone::Error && line.text == "The host runs room version 3, this game 4: update both to the same Ember.");
	line = JoinStatus(in, {});
	CHECK(line.tone == Tone::Neutral && line.text == "connected");

	// Beta 14 retest: the failed join ends in the same step as its fault; the screen keeps the reason after it.
	JoinOutcome outcome;
	CHECK(!outcome.Step(true, {"Looking for the host", Tone::Neutral}) && outcome.failure.empty());
	const JoinLine gone{"The room is closed or its host went offline: ask for a fresh code.", Tone::Error};
	CHECK(outcome.Step(false, gone));
	CHECK_EQ(outcome.failure, gone.text);
	CHECK(!outcome.Step(false, gone) && outcome.failure == gone.text); // kept while the player looks
	outcome.Clear();                                                  // edited the code, or joined again
	CHECK(outcome.failure.empty());
	CHECK(outcome.Step(true, gone) == false && outcome.failure.empty());
	CHECK(outcome.Step(false, {"idle", Tone::Neutral}) && outcome.failure.empty()); // seated and left: no error
}

// 10. The screens' rows: their ids, what is enabled, and the rule steps.
void Rows() {
	room::Rules d;
	CHECK(Ids(CreateRows(d, false)) == (std::vector<std::string>{"rotation", "first-to", "rounds", "timer", "visibility", "host"}));
	CHECK(Find(CreateRows(d, true), "visibility")->value == "Public");
	// Rounds over the game's own counts, held at their ends as the kit's value rows are.
	d.rounds = 1;
	CHECK(AdjustRules(d, "rounds", 1) && d.rounds == 3);
	CHECK(AdjustRules(d, "rounds", 1) && d.rounds == 5);
	CHECK(AdjustRules(d, "rounds", 1) && d.rounds == 5);
	CHECK(AdjustRules(d, "rounds", -1) && d.rounds == 3);
	d.timer = 99;
	CHECK(AdjustRules(d, "timer", 1) && d.timer == 0);
	CHECK(Find(CreateRows(d, false), "timer")->value == "No limit");
	CHECK(AdjustRules(d, "timer", -1) && d.timer == 99);
	// Mode is no longer a Create row: the built-in Endless lobby decides the pairing, so AdjustRules ignores "mode".
	CHECK(!AdjustRules(d, "mode", 1));
	CHECK(AdjustRules(d, "rotation", 1) && d.rotation == room::Rotation::LoserStays);
	CHECK(AdjustRules(d, "rotation", 1) && d.rotation == room::Rotation::BothRotate);
	CHECK(AdjustRules(d, "rotation", 1) && d.rotation == room::Rotation::BothRotate);
	d.firstTo = room::kMaxFirstTo;
	CHECK(AdjustRules(d, "first-to", 1) && d.firstTo == room::kMaxFirstTo);
	d.firstTo = 1;
	CHECK(AdjustRules(d, "first-to", -1) && d.firstTo == 1);
	CHECK(!AdjustRules(d, "stage", 1));
	CHECK(d.Valid());

	// Join: the code box is text (the on-screen keyboard), as long as a host's long ticket; Join waits for a code.
	auto join = JoinRows("", true);
	CHECK(Ids(join) == (std::vector<std::string>{"code", "join"}));
	CHECK(join[0].text && join[0].textLimit == kMaxCodeBytes && join[0].enabled);
	CHECK(!join[1].enabled);
	join = JoinRows(kCode, true);
	CHECK(join[0].value == kCode && join[1].enabled);
	CHECK(!JoinRows(kCode, false)[0].enabled && !JoinRows(kCode, false)[1].enabled);

	// The board: Ready first (the primary), the host's rows only on the host's machine, leaving last.
	room::Authority a = Members(2);
	const native::Inputs host = Bridge(0, 2), guest = Bridge(1, 2);
	const Board mine = BuildBoard(a.Now(), 0, View(0, host), host, {});
	const Board theirs = BuildBoard(a.Now(), 1, View(1, guest), guest, {});
	CHECK(Ids(BoardRows(mine)) == (std::vector<std::string>{"ready", "copy", "delay", "role", "options", "public", "leave"}));
	CHECK(Ids(BoardRows(theirs)) == (std::vector<std::string>{"ready", "copy", "delay", "role", "leave"}));
	CHECK(BoardRows(mine)[0].enabled && BoardRows(mine)[0].label == "Ready");
	// The code to share sits right after Ready: a short code, or the ticket while there is no code; none without either.
	CHECK(BoardRows(mine)[1].label == "Copy code" && BoardRows(mine)[1].enabled);
	Board shared = mine;
	shared.code = std::string(60, 'a');
	CHECK(BoardRows(shared)[1].label == "Copy ticket");
	shared.code.clear();
	CHECK(Ids(BoardRows(shared))[1] == "delay");
	CHECK(BoardRows(mine).back().confirm && BoardRows(mine).back().label == "Close room");
	CHECK(BoardRows(theirs).back().label == "Leave room");
	// Ready is for the table: the line's member has it, disabled.
	room::Authority three = Members(3);
	const Board line = BuildBoard(three.Now(), 2, View(2, Bridge(2, 3)), Bridge(2, 3), {});
	CHECK(!BoardRows(line)[0].enabled);
	// The members as speech reads them.
	const auto members = MemberRows(mine);
	CHECK(Ids(members) == (std::vector<std::string>{"member-0", "member-1"}));
	CHECK(members[0].info && members[0].userText && members[0].label == "FRaccie (you)");
	CHECK(Has(members[1].detail, "P2") && Has(members[1].detail, "delay Auto"));

	// The table options: Create's rules again, the host's to change in the lobby, a guest's to read.
	const auto options = TableOptionRows(mine, a.Now().rules);
	CHECK(Ids(options) == (std::vector<std::string>{"rotation", "first-to", "rounds", "timer", "visibility", "close-room"}));
	CHECK(Find(options, "rounds")->enabled && Find(options, "rounds")->adjustable);
	const auto read = TableOptionRows(theirs, a.Now().rules);
	CHECK(Ids(read) == (std::vector<std::string>{"rotation", "first-to", "rounds", "timer"}));
	for (const MenuEntry& e : read) CHECK(!e.enabled && !e.adjustable);

	// Online play's rows (case 1) and Settings': the name at the room's limit, kept while in a room.
	sf4e::netplay::PlayerPreferences p;
	auto player = SettingsRows(0, p, false);
	CHECK(Find(player, "name")->text && Find(player, "name")->textLimit == room::kMaxNameBytes && Find(player, "name")->enabled);
	CHECK(!Find(SettingsRows(0, p, true), "name")->enabled);
	CHECK(Find(player, "button-prompts") && Find(player, "speech") && Find(player, "controllers")->info);
	// Faster display: SF4 Ember's row, on by default, saved like the others.
	CHECK(p.fasterDisplay && Find(player, "faster-display") && Find(player, "faster-display")->enabled);
	CHECK(AdjustSettings(p, "faster-display", -1) && !p.fasterDisplay);
	CHECK(AdjustSettings(p, "faster-display", 1) && p.fasterDisplay);
	CHECK(Ids(SettingsRows(1, p, false)) == (std::vector<std::string>{"delay", "auto-style", "room-public"}));
	CHECK(Ids(SettingsRows(2, p, false)) == (std::vector<std::string>{"scale"}));
	// The delay row: Auto, then 0 to the largest; Auto before the smallest.
	CHECK(p.autoInputDelay);
	CHECK(AdjustSettings(p, "delay", 1) && !p.autoInputDelay && p.inputDelay == sf4e::MinimumInputDelay);
	CHECK(AdjustSettings(p, "delay", -1) && p.autoInputDelay);
	CHECK(AdjustSettings(p, "scale", 1) && std::fabs(p.interfaceScale - 1.05f) < 1e-4f);
	CHECK(AdjustSettings(p, "room-public", 1) && p.roomPublic);
	CHECK(AdjustSettings(p, "speech", 1) && p.speech.enabled);
	CHECK(AdjustSettings(p, "speech-volume", 1) && p.speech.volume == 100);
	CHECK(!AdjustSettings(p, "kick", 1));
	CHECK(p.Valid());
	CHECK(!SpeechSettingsRows(p.speech, true).empty() && SpeechSettingsRows(p.speech, true)[1].enabled);
	CHECK(!SpeechSettingsRows(p.speech, false)[0].enabled);
}

} // namespace

int main() {
	OnlineEntryGating();
	TwoInTheLobby();
	StagesAcrossAMatch();
	FourInALine();
	TwoVersusTwo();
	TheMatchStrip();
	Blockers();
	PublicRoomCards();
	JoinLines();
	Rows();
	std::puts("SfxtShell: all passed");
	return 0;
}
