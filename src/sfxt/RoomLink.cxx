#include "RoomLink.hxx"
#include "EmberNetClient.hxx"
#include "Expiry.hxx"
#include "Instance.hxx"
#include "NativeRoom.hxx"
#include "OnlineLobby.hxx"
#include "Reports.hxx"
#include "Room.hxx"
#include "FirstStart.hxx"
#include "Sfxt.hxx"
#include "ui/EmberOnline.hxx"
#include "ui/EmberSettings.hxx"
#include "ui/shell/SfxtShell.hxx"

#include <ui/ApplicationShell.hxx>
#include <ui/GameMenu.hxx>

#include <windows.h>
#include <shlobj.h>
#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <optional>

namespace sfxt::roomlink {
namespace {

// The room is read by the line pumps (the game's thread and Present's) and drawn on Present's; the battle glue is fed
// from both too (the lobby and the battle on the game's thread, the room on Present's).
std::recursive_mutex g_lock;
room::RoomBattle g_battle;

native::Origin BootOrigin(std::string& code) {
	const instance::RoomSpec spec = instance::BootRoom();
	code = spec.ticket;
	switch (spec.kind) {
	case instance::RoomKind::Host: return native::Origin::Host;
	case instance::RoomKind::Join: return native::Origin::Join;
	case instance::RoomKind::Hub: return native::Origin::Hub;
	case instance::RoomKind::None:
	case instance::RoomKind::Invalid: break;
	}
	return native::Origin::None;
}

// The Windows user's name as xlive shows it without a saved one (BUILD_PLAN I1, xlive's DisplayName: the ASCII of
// GetUserNameW, printable, without the spaces around it, at most 15), else "Player": Settings starts from the name the
// others see, and the first push to xlive changes nothing.
std::string UserName() {
	wchar_t name[257]{};
	DWORD size = static_cast<DWORD>(std::size(name));
	std::string ascii;
	if (GetUserNameW(name, &size))
		for (const wchar_t* c = name; *c; ++c)
			if (*c < 0x80) ascii += static_cast<char>(*c);
	const std::string out = room::PlayerName(ascii);
	return out.empty() ? "Player" : out;
}

// The settings' save, off the drawing thread (EmberSettings.hxx); null without a data dir. Never deleted: it lives as
// long as the process, and a save cut off at exit leaves the old file (json_file::Publish replaces it in one step).
ember::settings::Writer* g_writer;
std::string g_fileName; // with SFXT_NAME: the file's own player name, which the saves keep
std::uint64_t g_savedRevision;
std::string g_saveError;

// The player's settings from the data dir, once: the saved ones, or the defaults with the Windows user name.
void LoadSettings(ember::Online& o) {
	ember::settings::Saved defaults;
	defaults.preferences = o.Preferences();
	defaults.preferences.displayName = UserName();
	const std::wstring& dir = instance::DataDir();
	// SFXT_NAME wins (xlive signs in with it and keeps it): the shell, the board and the list show it too. The file keeps
	// its own name (SaveSettings).
	const auto pinName = [&o] {
		const char* fixed = getenv("SFXT_NAME");
		if (!fixed) return;
		g_fileName = o.Preferences().displayName;
		o.SetFixedName(room::FixedPlayerName(fixed));
		Log("settings: name \"%s\" from SFXT_NAME for this session", o.FixedName().c_str());
	};
	if (dir.empty()) {
		o.SetPreferences(defaults.preferences);
		pinName();
		Log("settings: no data dir, kept for this session only");
		return;
	}
	const ember::settings::Loaded loaded = ember::settings::Load(dir, defaults);
	const std::string file = instance::Utf8(dir) + "\\" + instance::Utf8(ember::settings::kFileName);
	switch (loaded.status) {
	case ember::settings::Loaded::Status::Read:
		Log("settings: read %s", file.c_str());
		if (!loaded.why.empty()) Log("settings: %s", loaded.why.c_str());
		break;
	case ember::settings::Loaded::Status::Missing: Log("settings: none yet (%s), the defaults", file.c_str()); break;
	case ember::settings::Loaded::Status::Defaults: Log("settings: %s not used: %s; the defaults", file.c_str(), loaded.why.c_str()); break;
	}
	// The one name rule (room::PlayerName, xlive's): a saved name the room would change (a hand-edited file, one saved
	// before the rule) is cleaned here, so Settings, the room list and the board show the name the others see.
	auto preferences = ember::Ported(loaded.saved.preferences);
	if (const std::string clean = room::PlayerName(preferences.displayName); clean != preferences.displayName) {
		Log("settings: name \"%s\" is \"%s\" by the name rule", preferences.displayName.c_str(), clean.empty() ? UserName().c_str() : clean.c_str());
		preferences.displayName = clean.empty() ? UserName() : clean;
	}
	o.SetPreferences(preferences);
	pinName();
	o.SetLastRoom(loaded.saved.lastRoom);
	o.SetHostedRooms(loaded.saved.hostedRooms);
	const auto& p = o.Preferences();
	Log("settings: name \"%s\", delay %s%s, create %s", p.displayName.c_str(), p.autoInputDelay ? "auto" : std::to_string(p.inputDelay).c_str(),
	    p.autoInputDelay ? "" : " frames", p.roomPublic ? "public" : "private");
	g_writer = new ember::settings::Writer(dir);
	g_savedRevision = o.SettingsRevision();
}

// NAME: Settings' player name to xlive, for the game's sign-in name and the next room's HELLO (a room keeps the name
// it was joined with: Settings locks the row there). Retried each pass until xlive is up; -2 is an older xlive.dll.
void PushName(const ember::Online& o) {
	static std::string pushed;
	const std::string& name = o.Preferences().displayName;
	if (name == pushed) return;
	const int r = EmberNetClient::Get().SetName(name);
	if (r == -1) return;
	pushed = name;
	const char* why = r == 1 ? "" : r == 0 ? ": SFXT_NAME holds it" : EmberNetClient::Get().Present() ? ": it has no EmberNet_SetName" : ": it is not Ember's";
	Log("settings: name \"%s\" %s xlive%s", name.c_str(), r == 1 ? "to" : "not to", why);
}

// The shell changed the settings: queue them; a failed write is logged once and shown in Settings. With g_lock held.
void SaveSettings(ember::Online& o) {
	if (!g_writer) return;
	if (o.SettingsRevision() != g_savedRevision) {
		g_savedRevision = o.SettingsRevision();
		auto preferences = o.Preferences();
		if (!o.FixedName().empty()) preferences.displayName = g_fileName; // SFXT_NAME is for the session, not the file
		g_writer->Queue({preferences, o.LastRoom(), o.HostedRooms()});
	}
	const std::string error = g_writer->GetStatus().error;
	if (error != g_saveError) {
		g_saveError = error;
		if (!error.empty()) Log("settings: not saved: %s", error.c_str());
		o.SetSettingsError(error);
	}
}

ember::Online& Room() {
	static ember::Online online = [] {
		std::string code;
		const native::Origin boot = BootOrigin(code);
		ember::Online o(boot, code);
		// Unattended runs (I11 SFXT_ROOM_AUTO_READY, the e2e harness): every seat is Ready again after each match.
		if (const char* auto_ = getenv("SFXT_ROOM_AUTO_READY"); auto_ && *auto_ && strcmp(auto_, "0")) {
			o.SetAutoReady(true);
			Log("room: SFXT_ROOM_AUTO_READY: this machine's seat is Ready whenever the room waits");
		}
		// I11 SFXT_ROOM_MODE (2V2, the e2e harness's 2v2 room): `2v2` makes a room this machine hosts a 2v2 table.
		if (const char* mode = getenv("SFXT_ROOM_MODE"); mode && !strcmp(mode, "2v2")) {
			o.SetHostMode(room::Mode::Pairs);
			Log("room: SFXT_ROOM_MODE=2v2: a room this machine hosts plays 2v2");
		}
		// I11 SFXT_ROOM_MEMBERS (2V2-FIX, the e2e harness): the room expects seats 0..n-1; its first match waits for them.
		if (const char* members = getenv("SFXT_ROOM_MEMBERS"); members && *members) {
			const int n = atoi(members);
			if (n > 1 && n <= room::kMaxMembers) {
				o.SetExpectedMembers(n);
				Log("room: SFXT_ROOM_MEMBERS=%d: a room this machine hosts starts its first match once seats 0..%d are in it (%u s at most)", n, n - 1,
				    static_cast<unsigned>(ember::Online::kSettleWaitMs / 1000));
			}
		}
		LoadSettings(o);
		return o;
	}();
	return online;
}

// FIRST-START: whether the game has its save yet (FirstStart.hxx), looked at every 2 s until it has, then never again.
bool HaveSave() {
	static std::mutex lock;
	std::lock_guard<std::mutex> hold(lock);
	static bool have;
	static DWORD lookedAt;
	static bool looked;
	if (have) return true;
	const DWORD now = GetTickCount();
	if (looked && now - lookedAt < 2000) return false;
	looked = true;
	lookedAt = now;
	// The game's own answer: with SFXT_DOCUMENTS=instance the sidecar's hook gives the instance's folder (Documents.cxx).
	wchar_t documents[MAX_PATH]{};
	if (FAILED(SHGetFolderPathW(nullptr, CSIDL_PERSONAL, nullptr, SHGFP_TYPE_CURRENT, documents))) return have = true; // cannot tell: do not hold
	const char* xuid = getenv("SFXT_SAVE_XUID");
	have = firststart::HasSave(documents, !(xuid && !strcmp(xuid, "online")));
	static bool told;
	if (have) Log("room: the game's save is there");
	else if (!told) Log("room: no save yet under %s: rooms wait for the first start", instance::Utf8(documents).c_str());
	told = true;
	return have;
}

sf4e::ui::ApplicationShell& Shell() {
	static sf4e::ui::ApplicationShell shell;
	return shell;
}

shell::Shell& SfxtShell() {
	static shell::Shell screens;
	return screens;
}

// EmberNet and the bridge this frame, as the native room read them.
native::Inputs Inputs() {
	native::Inputs in;
	EmberNetClient& net = EmberNetClient::Get();
	in.seated = net.Self(in.self);
	EmberNetMember members[native::kMaxMembers]{};
	const int count = (std::min)(net.Members(members, native::kMaxMembers), native::kMaxMembers);
	in.members.assign(members, members + (std::max)(count, 0));
	in.ticket = NetTicket();
	in.codeNote = NetCodeNote();
	in.netStatus = NetStatus();
	in.netFault = native::NetFaultOf(in.netStatus);
	in.dataTarget = RoomDataTarget();
	in.dataUpdate = RoomDataUpdate();
	// The data before the save: it is the lasting cause. Browsing the list stays allowed (List is not an entry).
	if (!expiry::OnlineAllowed()) in.blocked = expiry::Reason();
	else if (const std::string data = native::DataBlock(in.dataUpdate); !data.empty()) in.blocked = data;
	else if (!HaveSave()) in.blocked = firststart::kNoSave;
	in.warning = expiry::Incompatible();
	in.version = RoomVersion();
	in.rooms = ListedRoomsNow(in.listing);
	return in;
}

// SC1's native spawn does the bridge's part (NetHost and NetJoin start `sfxt-bridge host|join`); FLOW then takes the
// player on towards the game's lobby (StartNativeRoom arms it, NetLeave ends it).
void Do(const native::Effect& effect) {
	switch (effect.kind) {
	case native::Effect::Kind::None: return;
	case native::Effect::Kind::Host: Log("room: ember host"); NetHost(); return;
	case native::Effect::Kind::Join: Log("room: ember join %s", effect.text.c_str()); NetJoin(effect.text.c_str()); return;
	case native::Effect::Kind::Leave: Log("room: ember leave"); NetLeave(); return;
	case native::Effect::Kind::List: NetListRooms(); return;
	case native::Effect::Kind::SetPublic: Log("room: ember %s", effect.text.empty() ? "private" : "public"); NetPublic(effect.text); return;
	case native::Effect::Kind::Close: CloseRoomOverlay(); return;
	}
}

const char* OutcomeToken(room::Outcome outcome) {
	switch (outcome) {
	case room::Outcome::Side1: return "side1";
	case room::Outcome::Side2: return "side2";
	case room::Outcome::Draw: return "draw";
	case room::Outcome::Abandoned: return "abandoned";
	case room::Outcome::Failed: return "failed";
	}
	return "?";
}

// BETA3: the last failed match's why for the room board (Online::SetStatus), until the next match starts.
std::string g_battleProblem;

// The way to the game's lobby as the room board and the room's start read it (OnlineLobby.hxx), read before g_lock:
// the lobby's own lock is taken before this one on its side (SayLobbyOpen's MemberLobby).
struct LobbyFacts {
	bool onScreen = false;
	std::string progress, gaveUp;
};
LobbyFacts ReadLobby() { return {lobby::OnLobbyScreen(), lobby::Progress(), lobby::GaveUp()}; }

// The glue's notes and its report to the room; with g_lock held. A failed match (no battle within the limit, the game
// paired others, the session did not open) is said on the room board and sent once as a problem report (CR).
void FlushBattle() {
	for (const std::string& note : g_battle.TakeNotes()) Log("%s", note.c_str());
	if (const std::optional<room::BattleReport> r = g_battle.TakeReport()) {
		if (r->outcome == room::Outcome::Failed) {
			g_battleProblem = "Match " + std::to_string(r->match) + " failed: " + r->why + ". Ready again to retry.";
			reports::Problem("room match failed", r->why);
		}
		if (room::Client* client = Room().Client()) {
			client->Report(r->match, r->outcome, r->why);
			Log("room: match %u result %s%s%s sent to the room", r->match, OutcomeToken(r->outcome), r->why.empty() ? "" : ": ",
			    r->why.c_str());
		}
	}
}

void PumpLocked(const native::Inputs& in, const LobbyFacts& lobbyFacts) {
	ember::Online& room = Room();
	// B2: the parts of this game's fingerprint for the refusal notes; in.version (Inputs) has hashed them already.
	static const bool partsSet = (room.SetFingerprintParts(RoomFingerprint()), true);
	(void)partsSet;
	const DWORD now = GetTickCount();
	// BETA3: the room's start waits until its fighters are on the game's lobby screen; the board says what is waited for.
	std::array<bool, room::kMaxMembers> inLobby{};
	for (int seat = 0; seat < room::kMaxMembers; ++seat) inLobby[seat] = g_battle.MemberInLobby(seat);
	if (in.seated && in.self.seat >= 0 && in.self.seat < room::kMaxMembers) inLobby[in.self.seat] = lobbyFacts.onScreen;
	room.SetLobbySeats(inLobby);
	room.SetStatus(lobbyFacts.progress, !lobbyFacts.gaveUp.empty() ? lobbyFacts.gaveUp : g_battleProblem);
	room.Pump(now, in);
	if (room.TakeFailedJoin()) {
		Log("room: the join ended: %s", in.netStatus.c_str());
		NetEndFailedJoin();
	}
	for (const std::string& problem : room.TakeProblems()) reports::Problem("room lobby wait", problem);
	EmberNetClient& net = EmberNetClient::Get();
	for (const room::Send& send : room.TakeSends()) net.SendLine(send.to, send.line.c_str());
	if (const room::Client* client = room.Client()) {
		g_battle.SetSelf(client->Self());
		// CR: every report names the room's size (the members the bridge has up), set when it changes.
		reports::SetRoomSize(static_cast<int>(std::count_if(client->Peers().begin(), client->Peers().end(),
		                                                    [](const room::Peer& p) { return p.up; })));
	}
	for (const std::string& note : room.TakeNotes()) Log("%s", note.c_str());
	for (room::Event& e : room.TakeEvents()) {
		if (e.kind == room::Event::Kind::Start) {
			std::string fighters, watchers;
			for (const room::Machine& m : e.match.machines) fighters += (fighters.empty() ? "" : ",") + std::to_string(m.member);
			for (int w : e.match.spectators) watchers += (watchers.empty() ? "" : ",") + std::to_string(w);
			Log("room: match %u starts (%s, %zu machines, %zu watching): fighters %s, watchers %s", e.match.id,
			    e.match.rules.mode == room::Mode::Pairs ? "2v2" : "1v1", e.match.machines.size(), e.match.spectators.size(),
			    fighters.empty() ? "-" : fighters.c_str(), watchers.empty() ? "-" : watchers.c_str());
			g_battle.OnMatch(e.match, now);
			g_battleProblem.clear();
		} else if (e.kind == room::Event::Kind::Result) {
			Log("room: match %u over: %s (winners %zu)%s%s", e.result.match, OutcomeToken(e.result.outcome), e.result.winners.size(),
			    e.result.why.empty() ? "" : ", ", e.result.why.c_str());
		} else if (e.kind == room::Event::Kind::Closed) {
			Log("room: closed for this machine: %s", e.why.c_str());
		}
	}
	{
		const room::State* s = room.Client() ? room.Client()->Room() : nullptr;
		std::vector<int> members;
		if (s)
			for (const room::Member& m : s->members)
				if (m.compatible) members.push_back(m.id);
		g_battle.OnRoom(s && s->phase == room::Phase::Playing && s->match ? &*s->match : nullptr, members);
	}
	g_battle.Tick(now);
	FlushBattle();
	SaveSettings(room);
	PushName(room);
	// A room the host listed (Create's Public): the bridge's `!public` words, once per transition, per room (Online keys
	// this on the room epoch so a re-created public room re-lists; the old function-local static went stale across rooms).
	if (std::optional<std::string> pub = room.TakePublicListing(in)) NetPublic(*pub);
	// B165: a public room that could not be joined: the list again, so the dead entry goes.
	if (room.TakeListRefresh()) NetListRooms();
}

} // namespace

bool OnLine(int from, const std::string& line) {
	std::lock_guard<std::recursive_mutex> hold(g_lock);
	return Room().OnLine(from, line);
}

void Pump() {
	const native::Inputs in = Inputs();
	const LobbyFacts facts = ReadLobby();
	std::lock_guard<std::recursive_mutex> hold(g_lock);
	PumpLocked(in, facts);
}

void Report(std::uint32_t match, room::Outcome outcome, const std::string& why) {
	std::lock_guard<std::recursive_mutex> hold(g_lock);
	if (room::Client* client = Room().Client()) client->Report(match, outcome, why);
}

// BETA3: not the lobby screen itself (the room board opens there, with its input); BETA5: only the walk there, not the
// select and versus (they show).
bool Curtain() { return lobby::Walking(); }

// BETA6: the fighters' own pads drive the game's online select and stage select (the game syncs the picks between its
// members); a watcher of the room's match keeps its presses off them, it only watches.
bool HoldsMenus() {
	if (lobby::Walking()) return true;
	if (!lobby::InEndless() || lobby::OnLobbyScreen()) return false;
	std::lock_guard<std::recursive_mutex> hold(g_lock);
	return g_battle.Role() == room::BattleRole::Watcher;
}

bool LobbyFrame(bool open) {
	std::lock_guard<std::recursive_mutex> hold(g_lock);
	g_battle.OnLobby(open);
	FlushBattle();
	return g_battle.WantsReady();
}

void LeftHere(const char* why) {
	std::lock_guard<std::recursive_mutex> hold(g_lock);
	ember::Online& room = Room();
	if (!room.Client()) return;
	Log("room: this machine left: %s", why);
	room.Lifecycle({ui::NativeAction::Kind::Leave}, native::Inputs{}); // its Leave effect is the caller's bridge
}

void MemberLobby(int seat, bool here) {
	std::lock_guard<std::recursive_mutex> hold(g_lock);
	g_battle.OnMemberLobby(seat, here);
}

void BattlePlanned(int battle, const std::vector<room::PlannedMachine>& machines, int side0Slots) {
	std::lock_guard<std::recursive_mutex> hold(g_lock);
	g_battle.OnBattlePlan(battle, machines, side0Slots);
	FlushBattle();
}

void BattleOver(int battle, int winnerSide) {
	std::lock_guard<std::recursive_mutex> hold(g_lock);
	g_battle.OnBattleOver(battle, winnerSide);
	FlushBattle();
}

void BattleCancelled(int battle, const std::string& why) {
	std::lock_guard<std::recursive_mutex> hold(g_lock);
	g_battle.OnBattleCancelled(battle, why);
	FlushBattle();
}

float InterfaceScale() {
	std::lock_guard<std::recursive_mutex> hold(g_lock);
	return Room().Preferences().interfaceScale;
}

int InputDelay() {
	std::lock_guard<std::recursive_mutex> hold(g_lock);
	const room::Client* client = Room().Client();
	const room::State* s = client ? client->Room() : nullptr;
	return s && s->phase == room::Phase::Playing && s->match ? ember::MatchDelay(*s->match, client->Self()) : 0;
}


bool MatchLineup(bool& pairs, std::array<int, 4>& seats) {
	std::lock_guard<std::recursive_mutex> hold(g_lock);
	const std::optional<room::Match>& match = g_battle.Current();
	if (!match) return false;
	pairs = match->rules.mode == room::Mode::Pairs;
	seats = room::LobbySeatsOf(*match);
	return true;
}

std::string SelectStatus(bool waiting) {
	if (!waiting) return "Character select: picking characters...";
	std::lock_guard<std::recursive_mutex> hold(g_lock);
	const room::Client* client = Room().Client();
	const room::State* s = client ? client->Room() : nullptr;
	const std::optional<room::Match>& match = g_battle.Current();
	std::string names;
	if (s && match) {
		for (const room::Machine& m : match->machines) {
			if (m.member == client->Self()) continue;
			const room::Member* member = s->Find(m.member);
			if (!names.empty()) names += ", ";
			names += member && !member->name.empty() ? member->name : "member " + std::to_string(m.member);
		}
	}
	return "Character select: waiting for " + (names.empty() ? std::string("the other players") : names);
}

namespace {

// One frame of a shell over the room: the facts read before g_lock, then under it the pump and `draw(in, facts)` (the
// shell's frame, returning its effects). With `input` the effects are carried out after g_lock; without it (the game's
// menus are FLOW's now) the screens show, take no press, and their effects are dropped.
template <class Draw> void PumpAndDraw(bool input, Draw draw) {
	const native::Inputs in = Inputs();
	const LobbyFacts facts = ReadLobby();
	std::vector<native::Effect> effects;
	{
		std::lock_guard<std::recursive_mutex> hold(g_lock);
		PumpLocked(in, facts);
		if (!input) sf4e::ui::SetMenuInput({});
		effects = draw(in, facts);
	}
	if (input)
		for (const native::Effect& e : effects) Do(e);
}

std::vector<native::Effect> DrawEmber(const native::Inputs& in, const LobbyFacts&) { return Room().Frame(Shell(), in); }

} // namespace

void Frame() { PumpAndDraw(true, DrawEmber); }

// Over the game's lobby (input): the room board as the overlay draws it, its presses carried out.
void FrameCurtain(bool input) { PumpAndDraw(input, DrawEmber); }

namespace {

// The board's flow facts, with g_lock held after PumpLocked: the same the room was just fed (its lobby seats, its
// status), and the battle glue's.
shell::StageFacts StageFactsLocked(const LobbyFacts& lobbyFacts, const native::Inputs& in) {
	shell::StageFacts f;
	for (int seat = 0; seat < room::kMaxMembers; ++seat) f.inLobby[seat] = g_battle.MemberInLobby(seat);
	if (in.seated && in.self.seat >= 0 && in.self.seat < room::kMaxMembers) f.inLobby[in.self.seat] = lobbyFacts.onScreen;
	f.progress = lobbyFacts.progress;
	f.problem = !lobbyFacts.gaveUp.empty() ? lobbyFacts.gaveUp : g_battleProblem;
	f.battleLive = g_battle.InBattle();
	f.closed = Room().ClosedWhy();
	// formTeam stays None: the pairing's progress is below the presentation layer (LobbyPairing), not read here yet.
	return f;
}

} // namespace

void FrameSfxt(bool input) {
	PumpAndDraw(input, [input](const native::Inputs& in, const LobbyFacts& facts) {
		return SfxtShell().Frame(Room(), in, StageFactsLocked(facts, in), input);
	});
}

} // namespace sfxt::roomlink
