// The SFxT room (Room.hxx): up to four members over the bridge's star, host-authoritative,
// winner stays. Messages are text lines over the bridge's reliable streams (PeerSend /
// PeerReceive), protocol 2. A guest talks to the host only; the host passes on what is for
// the other player of a match.
//   guest -> host
//     hello 2 <fingerprint> [name]  on connect: what game data it runs, who it is
//     pick <fighter> <fighter>      its team (point, partner), "RYU/costume/colour"
//     ready 0|1                     its ready flag (a new pick clears it)
//     over <match> <side>           a match it played reached its result screen: the side that
//                                   won (0 P1, 1 P2), -1 unknown, -2 abandoned (no opponent)
//   host -> guests
//     you <id>                      (to one) its member id, 1..3
//     member <id> <ready> <fighter> <fighter> <streak> <fingerprint> [name]
//     gone <id>                     that member left
//     line <match> <started> <stage> <id,id,...|->  the line: its first two play (P1, P2)
//     start <match> <p1> <p2> <f0,f1,f2,f3> <stage> that match: its two players force it into Versus
//   between a match's two players (through the host when both are guests)
//     setting <hex>                 P1's serialized Battle::Setting (Match.cxx)
//     sum <match> <frame> <checksum>  the desync check's (Sidecar.cxx)
#include "Room.hxx"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>

#include "Expiry.hxx"
#include "Guests.hxx"
#include "NativeRoom.hxx"
#include "net/VoiceLanguage.hxx"
#include "Reports.hxx"
#include "SidecarSound.hxx"
#include "RoomLink.hxx"
#include "Sfxt.hxx"
#include "patch/Patch.hxx"
#include "patch/Redirect.hxx"

namespace sfxt {
namespace {

// 2: the star room. 3 (beta 13): the battle sounds are part of the sim (voice stubs end on their cue length, the voice
// chain and every human's voice lines run in it), so a beta 12 peer would desync. 4 (beta 14): the battle voice ACBs
// are gameplay files of the fingerprint (patch/manifest.json), so every fingerprint changed. Not expiry::kBuild: that
// names what our server (room list, codes) serves.
constexpr int kProtocol = 4;
constexpr int kMembers = 4; // the host and the bridge's three guests

struct Member {
	bool present = false, ready = false;
	int streak = 0; // matches won in a row
	std::string name, fingerprint;
	ui::Pick pick;
};

struct Room {
	bool open = false, host = false, started = false, listed = false;
	bool dirty = false;   // host: the guests' copy of the room is out of date (Broadcast)
	int me = -1;          // this player's member id: 0 the host, 1..3 a guest, -1 until the host says
	Member members[kMembers];
	Member joining;       // a guest's own, until the host has given it an id
	std::vector<int> line; // members waiting, in order: the first two play
	int match = 0;         // the last match started
	int players[2] = {-1, -1}; // that match's P1 and P2, while it runs
	int paired[2] = {-1, -1};  // host: the two the bridge carries GGPO between
	// Host: the last match's players, until both have reached its result screen (or kSettleMs): the
	// bridge still carries their GGPO, so the one a few frames behind gets there too.
	int finished[2] = {-1, -1};
	unsigned finishedSeen = 0; // bit 0 its P1 is there, bit 1 its P2
	DWORD finishedAt = 0;
	DWORD appliedAt = 0;  // this player's match was forced (Apply), until its battle is on
	int side = -1, opponent = -1; // this player's next match, as its session was opened for
	std::string stage = "UWZ/0";
	std::string setting; // P1's Battle::Setting (hex), until P2's Versus takes it

	Member& Self() { return me >= 0 ? members[me] : joining; }
	bool Playing() const { return started && me >= 0 && (players[0] == me || players[1] == me); }
	int Opponent() const { return players[0] == me ? players[1] : players[1] == me ? players[0] : -1; }
	// The two who play next, or play now: -1 for a missing one.
	std::pair<int, int> Front() const {
		if (started) return {players[0], players[1]};
		return {line.size() > 0 ? line[0] : -1, line.size() > 1 ? line[1] : -1};
	}
	bool Settling() const {
		return finished[0] >= 0 && finishedSeen != 3 && GetTickCount() - finishedAt < 15000;
	}
	void Seen(int id) {
		if (id == finished[0]) finishedSeen |= 1;
		if (id == finished[1]) finishedSeen |= 2;
	}
	int Place(int id) const { // in line, from 0; -1 not in it
		auto it = std::find(line.begin(), line.end(), id);
		return it == line.end() ? -1 : static_cast<int>(it - line.begin());
	}
} g_room;
std::string g_closed; // why the last room closed by itself, until another opens
int g_roomDelay;      // this player's input delay choice, 0 = Auto (OpenSession)

// FNV-1a over a file: enough to tell two copies of the game data apart.
// ponytail: not a cryptographic hash; it only has to catch honest mismatches.
unsigned long long HashFile(const char* path) {
	FILE* f = nullptr;
	if (fopen_s(&f, path, "rb") || !f) return 0;
	unsigned long long h = 1469598103934665603ull;
	unsigned char buffer[4096];
	for (size_t n; (n = fread(buffer, 1, sizeof buffer, f)) > 0;)
		for (size_t i = 0; i < n; ++i) h = (h ^ buffer[i]) * 1099511628211ull;
	fclose(f);
	return h;
}

// The gameplay data both peers must share, as the game reads it (the Ember SFxT Patch overlay applied):
// "patch=<id>-<version>;gameplay=<hash>;content=<hash>" from patch\manifest.json beside the sidecar
// (docs/design/patch/EMBER_PATCH.md). Without a manifest, the three lua tables as before:
// "const.lua=<hash>;const00.lua=<hash>;arcade_const.lua=<hash>". The game build is not part of it: every
// listed build runs the same 2013 gameplay code (docs/design/patch/VERSIONS.md). Then ";voice=jpn" or ";voice=other":
// the voice language is part of the sim (net/VoiceLanguage.hxx), so peers with different voices are refused too. Last
// ";sim=voices" or ";sim=stock": whether this build runs the voices in the sim (VoicesInSim: Community, not yet Steam),
// so the two builds, whose sims now differ, are refused as different game builds; ";sim=unpatched" for a Community
// game whose voice human test did not patch (VoicePatchFailed), whose sim is neither.
std::string VoicePart(const std::wstring& game) {
	char cfg[4] = {};
	bool haveCfg = false;
	if (FILE* f = _wfopen((game + L"\\language.cfg").c_str(), L"rb")) {
		haveCfg = fread(cfg, 1, 3, f) == 3;
		fclose(f);
	}
	char registry[256] = {};
	bool haveRegistry = false;
	HKEY key = nullptr;
	if (!RegOpenKeyExA(HKEY_LOCAL_MACHINE, "SOFTWARE\\CAPCOM\\Street Fighter X Tekken", 0, KEY_QUERY_VALUE, &key)) {
		DWORD type = 0, size = sizeof registry - 1;
		haveRegistry = !RegQueryValueExA(key, "Language", nullptr, &type, reinterpret_cast<BYTE*>(registry), &size);
		RegCloseKey(key);
	}
	return net::JapaneseVoices(haveCfg ? cfg : nullptr, haveRegistry ? registry : nullptr) ? ";voice=jpn" : ";voice=other";
}

const std::string& Fingerprint() {
	static std::string fingerprint = [] {
		HMODULE self = nullptr;
		GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
		                   reinterpret_cast<LPCWSTR>(&Fingerprint), &self);
		wchar_t sidecar[MAX_PATH];
		GetModuleFileNameW(self, sidecar, MAX_PATH);
		if (wchar_t* slash = wcsrchr(sidecar, L'\\')) slash[1] = 0;
		const std::wstring game = patch::GameFolder();
		std::string out = patch::DataFingerprint(std::wstring(sidecar) + L"patch\\manifest.json", game);
		// The guests' patches (Guests.hxx State): a peer whose guests differ would load other characters' data.
		const std::string sim = std::string(VoicesInSim() ? ";sim=voices" : VoicePatchFailed() ? ";sim=unpatched" : ";sim=stock") +
		                        ";guests=" + guests::Name(guests::CurrentState());
		if (!out.empty()) return out + VoicePart(game) + sim;
		for (const char* file : {"const.lua", "const00.lua", "arcade_const.lua"}) { // fopen is hooked too: the overlay's when served
			char part[64];
			const std::string path = patch::Narrow(game + L"\\patch\\CMN\\boot\\game\\" + patch::Widen(file));
			sprintf_s(part, "%s%s=%016llx", out.empty() ? "" : ";", file, HashFile(path.c_str()));
			out += part;
		}
		return out + VoicePart(game) + sim;
	}();
	return fingerprint;
}

// The manifest's names for the room's data texts (patch::GameDataNames), read once like the fingerprint.
const patch::DataNames& Names() {
	static const patch::DataNames names = [] {
		HMODULE self = nullptr;
		GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
		                   reinterpret_cast<LPCWSTR>(&Names), &self);
		wchar_t sidecar[MAX_PATH];
		GetModuleFileNameW(self, sidecar, MAX_PATH);
		if (wchar_t* slash = wcsrchr(sidecar, L'\\')) slash[1] = 0;
		patch::DataNames names = patch::GameDataNames(std::wstring(sidecar) + L"patch\\manifest.json", patch::GameFolder());
		// The build line names the exe's code ("Community Fix v1.1" for every release of it); this one names the release.
		if (!names.target.empty()) Log("sidecar: game data: %s", names.update.empty() ? names.target.c_str() : names.update.c_str());
		return names;
	}();
	return names;
}

// The version on the public room list: the room protocol and the game data, so the
// browser marks a room this game could not play with.
const std::string& Version() {
	static const std::string version = [] {
		unsigned long long h = 1469598103934665603ull;
		for (unsigned char c : Fingerprint()) h = (h ^ c) * 1099511628211ull;
		char text[32];
		sprintf_s(text, "%d-%08llx", kProtocol, h & 0xFFFFFFFF);
		return std::string(text);
	}();
	return version;
}

// Why a member's game differs from this one ("Different game data: const.lua"); empty when compatible.
std::string Mismatch(const std::string& theirs) {
	if (theirs.empty() || theirs == Fingerprint()) return {};
	if (theirs.rfind("protocol-", 0) == 0) return "Different Ember version: update both";
	std::string files;
	bool voices = false, builds = false, unpatched = false, patches = false, guests = false;
	std::istringstream mine(Fingerprint()), other(theirs);
	for (std::string a, b; std::getline(mine, a, ';') && std::getline(other, b, ';');)
		if (a != b && a.rfind("voice=", 0) == 0) voices = true;
		else if (a != b && a.rfind("sim=", 0) == 0) {
			builds = true;
			unpatched = a == "sim=unpatched" || b == "sim=unpatched";
		} else if (a != b && a.rfind("guests=", 0) == 0) guests = true;
		else if (a != b && a.rfind("patch=", 0) == 0) patches = true;
		else if (a != b) files += (files.empty() ? "" : ", ") + a.substr(0, a.find('='));
	if (unpatched) return "Ember's voice patch failed in one game (its sfxt.log says so): restart that game";
	if (builds) return "Different game build (Steam / Community): play on the same one";
	if (guests && files.empty()) return "Different Ember build: guest characters (update both to the same SFxT Ember)";
	if (voices && files.empty()) return "Different voice language (Japanese or not): set the same in both games";
	if (patches) return "Different Ember SFxT Patch (another SFxT Ember): update both to the same SFxT Ember";
	// B169: the same Ember on other data; this game's own cause when it knows it (an outdated release), else what is needed.
	if (!Names().update.empty()) return Names().update;
	if (voices) files += ", voice language";
	return "Different game data (" + (files.empty() ? std::string("unknown") : files) + "): everyone needs " +
	       (Names().target.empty() ? std::string("the same game data") : Names().target) + " and the same Ember";
}

std::string FighterText(const ui::Fighter& f) {
	char text[32];
	sprintf_s(text, "%s/%d/%d", f.chara.empty() ? "RYU" : f.chara.c_str(), f.costume, f.colour);
	return text;
}

ui::Fighter ParseFighter(const std::string& text) {
	ui::Fighter f;
	char code[8] = {};
	sscanf_s(text.c_str(), "%7[^/]/%d/%d", code, static_cast<unsigned>(sizeof code), &f.costume, &f.colour);
	f.chara = code;
	return f;
}

std::string TeamText(const ui::Pick& p) { return FighterText(p.team[0]) + " " + FighterText(p.team[1]); }

std::string NameOf(int id) {
	if (id < 0 || id >= kMembers || !g_room.members[id].present) return "?";
	return g_room.members[id].name;
}

void Send(const std::string& line) {
	PeerSend(line);
	Log("room: -> %s", line.c_str());
}

void SendTo(int id, const std::string& line) {
	PeerSend("@" + std::to_string(id) + " " + line);
	Log("room: -> %d %s", id, line.c_str());
}

// A guest's own pick and ready, to the host.
void SendSelf() {
	const Member& me = g_room.Self();
	Send("pick " + TeamText(me.pick));
	Send(std::string("ready ") + (me.ready ? "1" : "0"));
}

// This player's GGPO session faces its next opponent from the right side; a new one when either changed.
void UpdateSide() {
	const auto [a, b] = g_room.Front();
	const int me = g_room.me;
	const int side = me < 0 ? -1 : a == me ? 0 : b == me ? 1 : -1;
	const int opponent = side == 0 ? b : side == 1 ? a : -1;
	if (side >= 0 && opponent >= 0 && (side != g_room.side || opponent != g_room.opponent)) {
		Log("room: next match as P%d against %s", side + 1, NameOf(opponent).c_str());
		NetSetSide(side == 0);
	}
	if (opponent >= 0 || side < 0) g_room.side = side, g_room.opponent = opponent;
}

// Host: the bridge carries GGPO between the two who play next (the last two while they settle).
void Pair() {
	auto [a, b] = g_room.Settling() ? std::pair<int, int>{g_room.finished[0], g_room.finished[1]} : g_room.Front();
	if (a < 0 || b < 0) a = b = -1;
	if (a == g_room.paired[0] && b == g_room.paired[1]) return;
	g_room.paired[0] = a;
	g_room.paired[1] = b;
	NetPair(a, b);
	Log("room: GGPO between %d and %d", a, b);
}

// Host: the room as the guests see it, once a frame at most when it changed.
void Broadcast() {
	if (!g_room.host || !g_room.dirty) return;
	g_room.dirty = false;
	Pair();
	UpdateSide();
	for (int id = 0; id < kMembers; ++id) {
		const Member& m = g_room.members[id];
		if (!m.present) continue;
		char head[32];
		sprintf_s(head, "member %d %d ", id, m.ready ? 1 : 0);
		PeerSend(head + TeamText(m.pick) + " " + std::to_string(m.streak) + " " + m.fingerprint + " " + m.name);
	}
	std::string ids;
	for (int id : g_room.line) ids += (ids.empty() ? "" : ",") + std::to_string(id);
	Send("line " + std::to_string(g_room.match) + " " + (g_room.started ? "1 " : "0 ") + g_room.stage + " " + (ids.empty() ? "-" : ids));
}

// The match's two players force the same match into their next Versus.
void Apply(const std::string& picks, const std::string& stage) {
	g_room.setting.clear();
	g_room.appliedAt = GetTickCount();
	UpdateSide();
	NetSetBattle(g_room.match);
	ForceMatch(picks.c_str(), stage.c_str(), true);
	EnterVersus();
}

// Host: when the first two in line are both ready, their match starts.
void TryStart() {
	if (!g_room.host || g_room.started || g_room.Settling() || g_room.line.size() < 2) return;
	const int a = g_room.line[0], b = g_room.line[1];
	const Member &p = g_room.members[a], &q = g_room.members[b];
	if (!p.ready || !q.ready || !Mismatch(p.fingerprint).empty() || !Mismatch(q.fingerprint).empty()) return;
	const std::string picks =
	    FighterText(p.pick.team[0]) + "," + FighterText(p.pick.team[1]) + "," + FighterText(q.pick.team[0]) + "," + FighterText(q.pick.team[1]);
	++g_room.match;
	g_room.started = true;
	g_room.players[0] = a;
	g_room.players[1] = b;
	g_room.dirty = true;
	Send("start " + std::to_string(g_room.match) + " " + std::to_string(a) + " " + std::to_string(b) + " " + picks + " " + g_room.stage);
	Pair();
	if (g_room.Playing()) Apply(picks, g_room.stage);
}

// Host: the match is over, `won` by its P1 (0) or P2 (1); -1 unknown, -2 abandoned. Winner stays:
// at the front of the line (and the P1 side), the loser behind everyone else. An unknown result
// keeps P1 in front; an abandoned match keeps whoever is still there in front.
void Finish(int won, int from) {
	if (!g_room.started) return g_room.Seen(from);
	const int p1 = g_room.players[0], p2 = g_room.players[1];
	g_room.finished[0] = p1;
	g_room.finished[1] = p2;
	g_room.finishedSeen = 0;
	g_room.finishedAt = GetTickCount();
	g_room.Seen(from);
	for (int id : {p1, p2})
		if (!g_room.members[id].present) g_room.Seen(id);
	Member *a = &g_room.members[p1], *b = &g_room.members[p2];
	std::vector<int> next;
	if (won == -2) {
		for (int id : {p1, p2})
			if (g_room.members[id].present) next.push_back(id);
	} else {
		const int winner = won == 1 ? p2 : p1, loser = winner == p1 ? p2 : p1;
		if (won >= 0) ++g_room.members[winner].streak, g_room.members[loser].streak = 0;
		next.push_back(winner);
		for (int id : g_room.line)
			if (id != p1 && id != p2) next.push_back(id);
		next.push_back(loser);
	}
	if (won == -2)
		for (int id : g_room.line)
			if (id != p1 && id != p2) next.push_back(id);
	g_room.line = next;
	a->ready = b->ready = false;
	g_room.started = false;
	g_room.players[0] = g_room.players[1] = -1;
	g_room.dirty = true;
	Log("room: match %d over: %s", g_room.match,
	    won == 0 || won == 1 ? (NameOf(won ? p2 : p1) + " won").c_str() : won == -1 ? "winner unknown, P1 stays" : "abandoned");
}

void Close(const std::string& why) {
	if (!g_room.open) return;
	Log("room: closed, %s", why.c_str());
	reports::Problem("room closed", why);
	ForceMatch(nullptr, nullptr, false); // the rest of this battle, and the next Versus, are the game's own
	NetLeave();
	g_room = {};
	g_closed = why;
}

// Host: a guest left the room.
void Leave(int id) {
	if (id <= 0 || id >= kMembers || !g_room.members[id].present) return;
	Log("room: %s left", g_room.members[id].name.c_str());
	g_room.members[id] = {};
	if (g_room.started && (g_room.players[0] == id || g_room.players[1] == id)) Finish(-2, id);
	g_room.Seen(id);
	g_room.line.erase(std::remove(g_room.line.begin(), g_room.line.end(), id), g_room.line.end());
	Send("gone " + std::to_string(id));
	g_room.dirty = true;
}

// What a match's two players send each other: P2 takes it here, or the host passes it on.
void ForOpponent(int from, const std::string& verb, const std::string& line, std::istringstream& in) {
	const int to = g_room.players[0] == from ? g_room.players[1] : g_room.players[1] == from ? g_room.players[0] : -1;
	if (to < 0) return;
	if (to != g_room.me) return PeerSend("@" + std::to_string(to) + " " + line);
	if (verb == "setting") {
		in >> g_room.setting;
	} else {
		int match = -1, frame = -1;
		unsigned sum = 0;
		in >> match >> frame >> std::hex >> sum;
		if (in) NetPeerChecksum(match, frame, sum);
	}
}

void OnHostLine(int from, const std::string& line) {
	std::istringstream in(line);
	std::string verb;
	in >> verb;
	if (verb == "sum" || verb == "setting") return ForOpponent(from, verb, line, in); // not logged: many, or long
	Log("room: <- %d %.80s", from, line.c_str());
	if (from == 0) { // the bridge itself
		if (verb == "!left") Close("the room's connection ended");
		return;
	}
	if (from >= kMembers) return;
	Member& m = g_room.members[from];
	if (verb == "!left") {
		Leave(from);
	} else if (verb == "hello") {
		if (m.present) return;
		int version = 0;
		in >> version >> m.fingerprint;
		std::getline(in >> std::ws, m.name);
		if (version != kProtocol) m.fingerprint = "protocol-" + std::to_string(version);
		if (m.name.empty()) m.name = "Player " + std::to_string(from + 1);
		m.present = true;
		m.streak = 0;
		g_room.line.push_back(from);
		SendTo(from, "you " + std::to_string(from));
		g_room.dirty = true;
	} else if (!m.present) {
		return;
	} else if (verb == "pick") {
		std::string a, b;
		in >> a >> b;
		m.pick.team[0] = ParseFighter(a);
		m.pick.team[1] = ParseFighter(b);
		m.ready = false;
		g_room.dirty = true;
	} else if (verb == "ready") {
		int ready = 0;
		in >> ready;
		m.ready = ready != 0;
		g_room.dirty = true;
	} else if (verb == "over") {
		int match = 0, won = -1;
		in >> match >> won;
		if (match == g_room.match) Finish(won, from); // or, the second of its players, now there too
	}
	TryStart();
}

void OnGuestLine(const std::string& line) {
	std::istringstream in(line);
	std::string verb;
	in >> verb;
	if (verb == "sum") {
		int match = -1, frame = -1;
		unsigned sum = 0;
		in >> match >> frame >> std::hex >> sum;
		if (in) NetPeerChecksum(match, frame, sum);
		return;
	}
	if (verb == "setting") {
		in >> g_room.setting;
		return; // too long a line to log
	}
	if (verb != "member") Log("room: <- %.80s", line.c_str());
	if (verb == "!left") {
		Close(g_room.me < 0 ? std::string("could not join (") + NetStatus() + ")" : "the host left");
	} else if (verb == "you") {
		int id = -1;
		in >> id;
		if (id <= 0 || id >= kMembers) return;
		g_room.me = id;
		g_room.members[id] = g_room.joining;
		g_room.members[id].present = true;
		SendSelf();
	} else if (verb == "member") {
		int id = -1, ready = 0, streak = 0;
		std::string a, b, fingerprint, name;
		in >> id >> ready >> a >> b >> streak >> fingerprint;
		std::getline(in >> std::ws, name);
		if (id < 0 || id >= kMembers) return;
		Member& m = g_room.members[id];
		if (id != g_room.me) { // this player's own pick and ready are its own
			m.ready = ready != 0;
			m.pick.team[0] = ParseFighter(a);
			m.pick.team[1] = ParseFighter(b);
			m.fingerprint = fingerprint;
		}
		m.present = true;
		m.streak = streak;
		m.name = name;
	} else if (verb == "gone") {
		int id = -1;
		in >> id;
		if (id >= 0 && id < kMembers && id != g_room.me) g_room.members[id] = {};
	} else if (verb == "line") {
		int match = 0, started = 0;
		std::string ids;
		in >> match >> started >> g_room.stage >> ids;
		g_room.line.clear();
		std::istringstream list(ids);
		for (std::string id; std::getline(list, id, ',');)
			if (id != "-") g_room.line.push_back(atoi(id.c_str()));
		if (!g_room.Playing()) { // a player's match is its own until its result screen (RoomMatchOver)
			g_room.match = match;
			g_room.started = started != 0;
			g_room.players[0] = started && g_room.line.size() > 0 ? g_room.line[0] : -1;
			g_room.players[1] = started && g_room.line.size() > 1 ? g_room.line[1] : -1;
		}
		UpdateSide();
	} else if (verb == "start") {
		int match = 0, a = -1, b = -1;
		std::string picks, stage;
		in >> match >> a >> b >> picks >> stage;
		g_room.match = match;
		g_room.players[0] = a;
		g_room.players[1] = b;
		g_room.started = true;
		g_room.stage = stage;
		if (g_room.Playing()) Apply(picks, stage);
	}
}

void OnPeer(int from, const std::string& line) {
	if (!g_room.open) return;
	if (g_room.host) OnHostLine(from, line);
	else OnGuestLine(line);
}

void Open(bool host, const std::string& ticket) {
	if (!expiry::OnlineAllowed()) { // the room screen says why (RoomViewNow)
		Log("room: not opened: %s", expiry::Reason().c_str());
		return;
	}
	if (const std::string data = native::DataBlock(RoomDataUpdate()); !data.empty()) { // an outdated release (EMBER_PATCH.md)
		Log("room: not opened: %s", data.c_str());
		return;
	}
	g_room = {};
	g_closed.clear();
	g_room.open = true;
	g_room.host = host;
	const char* name = getenv("SFXT_NAME");
	if (host) {
		g_room.me = 0;
		g_room.line = {0};
		g_room.dirty = true;
	}
	Member& me = g_room.Self();
	me.present = true;
	me.name = name ? name : host ? "Player 1" : "";
	me.fingerprint = Fingerprint();
	me.pick.team[0].chara = host ? "RYU" : "KAZ";
	me.pick.team[1].chara = host ? "KEN" : "JIN";
	if (host) NetHost();
	else NetJoin(ticket.c_str());
	// The bridge holds this until the host is connected, then it is the first line it reads.
	if (!host) Send("hello " + std::to_string(kProtocol) + " " + Fingerprint() + (me.name.empty() ? "" : " " + me.name));
	Log("room: %s, fingerprint %s", host ? "hosting" : "joining", Fingerprint().c_str());
}

// Unattended runs (two-peer self-test): SFXT_ROOM=host or join:<ticket> opens the room
// once the game is up, and readies as soon as this player's next opponent is there.
void AutoRoom() {
	static const char* mode = getenv("SFXT_ROOM");
	static int frames;
	static bool opened; // once: a room that closes stays closed
	if (!mode) return;
	// With Ember's xlive (EmberNet) SFXT_ROOM is the native room's, started at boot by StartBootRoom. Opening this
	// legacy room as well would call StartNativeRoom again ~2400 frames in: StopBridge kills the seated room's bridge
	// and a second one fails on the same base port (M1 two-pc run 20261109-023640: AddrInUse, the guest dropped).
	if (NativeRoom()) return;
	if (!g_room.open) {
		if (opened || ++frames < 2400) return; // past boot loading (the asset integrity check has failed when the room started during it)
		if (!strcmp(mode, "host")) Open(true, "");
		else if (!strncmp(mode, "join:", 5)) Open(false, mode + 5);
		else mode = nullptr;
		opened = true;
		return;
	}
	Member& me = g_room.Self();
	const auto [a, b] = g_room.Front();
	if (!me.ready && !g_room.started && g_room.me >= 0 && a >= 0 && b >= 0 && (a == g_room.me || b == g_room.me)) {
		me.ready = true;
		if (g_room.host) g_room.dirty = true;
		else Send("ready 1");
		TryStart();
	}
}

} // namespace

void WarmRoomVersion() {
	const DWORD start = GetTickCount();
	Version();
	Names();
	// Once per run: what this game sends as its room version, the parts it comes from, and what hashing them cost.
	Log("room: version %s, fingerprint %s (%lu ms)", Version().c_str(), Fingerprint().c_str(), GetTickCount() - start);
}

void RoomMatchOver() {
	if (!g_room.open || !g_room.Playing()) return;
	// ponytail: a player still on its result screen when its next match starts gets the start
	// there too (Change Character); both players reach the screen on the same synced frame.
	const int won = NetMatchWinner();
	g_room.appliedAt = 0;
	// Each match a player played, with the log: its winner, counters, rollbacks and the room's line.
	reports::Problem(won < 0 ? "room match, winner unknown" : "room match",
	                 "match " + std::to_string(g_room.match) + ": " + NameOf(g_room.players[0]) + " vs " + NameOf(g_room.players[1]) + ", " +
	                     (won < 0 ? std::string("winner unknown") : "P" + std::to_string(won + 1) + " won") + " (" + (g_room.host ? "host" : "guest") + ")");
	g_room.Self().ready = false;
	if (g_room.host) {
		Finish(won, g_room.me);
	} else {
		Send("ready 0");
		Send("over " + std::to_string(g_room.match) + " " + std::to_string(won));
		g_room.started = false; // until the host's line says what comes next
		g_room.players[0] = g_room.players[1] = -1;
	}
	OpenRoomOverlay();
}

bool RoomPeerLost(const char* why, int match) {
	if (!g_room.open) return false;
	if (!g_room.Playing() || match != g_room.match) { // a finished match's session: nothing to end
		Log("room: match %d's session ended, %s", match, why);
		return true;
	}
	g_room.appliedAt = 0;
	Log("room: match %d ended, %s", g_room.match, why);
	if (g_room.Playing()) reports::Problem("room match abandoned", "match " + std::to_string(g_room.match) + ": " + why);
	ForceMatch(nullptr, nullptr, false); // the rest of this battle, and the next Versus, are the game's own
	if (g_room.Playing()) {
		g_room.Self().ready = false;
		if (g_room.host) {
			Finish(-2, g_room.me);
		} else {
			Send("ready 0");
			Send("over " + std::to_string(g_room.match) + " -2");
			g_room.started = false;
			g_room.players[0] = g_room.players[1] = -1;
		}
	}
	// The room goes on: a guest whose host is gone hears it from the bridge ("!left") and closes then.
	return true;
}

bool RoomLeads() { return g_room.Playing() && g_room.players[0] == g_room.me; }
// The legacy room screen's choice, else the Ember room's for its running match (SETTINGS: the player's delay row).
int RoomInputDelay() { return g_roomDelay ? g_roomDelay : roomlink::InputDelay(); }

void RoomSendOpponent(const std::string& line) {
	if (!g_room.Playing()) return;
	if (g_room.host) PeerSend("@" + std::to_string(g_room.Opponent()) + " " + line);
	else PeerSend(line); // the host takes it, or passes it on
}

void RoomSendSetting(const std::string& hex) { RoomSendOpponent("setting " + hex); }

bool RoomTakeSetting(std::string& hex) {
	RoomPump();
	if (g_room.setting.empty()) return false;
	hex = std::move(g_room.setting);
	g_room.setting.clear();
	return true;
}

void RoomPump() {
	int from = 0;
	for (std::string line; PeerReceive(from, line);) OnPeer(from, line);
	if (g_room.host && g_room.finished[0] >= 0 && !g_room.Settling()) { // both there, or long enough
		Log("room: match %d settled (%u)", g_room.match, g_room.finishedSeen);
		g_room.finished[0] = g_room.finished[1] = -1;
		g_room.dirty = true; // pairs the next two
		TryStart();
	}
	if (g_room.appliedAt && NetBattleMatch() == g_room.match) g_room.appliedAt = 0;
	if (g_room.appliedAt && g_room.Playing() && GetTickCount() - g_room.appliedAt > 40000) {
		reports::Problem("room match did not start", "match " + std::to_string(g_room.match) + ": not in its battle 40 s after the start (" +
		                                                     (g_room.host ? "host" : "guest") + ")");
		g_room.appliedAt = 0;
	}
	Broadcast();
	AutoRoom();
}

const std::vector<std::string>& RoomStages() {
	static const std::vector<std::string> stages = {"UWZ", "JUR", "ELV", "DET", "HFP", "BFU", "MAD", "MSR", "ANT", "PDB"};
	return stages;
}

ui::RoomView RoomViewNow() {
	ui::RoomView view;
	const Room& r = g_room;
	view.isHost = r.host;
	view.ticket = r.open ? NetTicket() : "";
	view.stage = r.stage;
	view.phase = r.Playing() ? ui::Phase::Starting : ui::Phase::Lobby;
	const auto [a, b] = r.Front();
	const int place = r.me >= 0 ? r.Place(r.me) : -1;
	const std::string data = native::DataBlock(RoomDataUpdate());
	const std::string notice = !expiry::Reason().empty() ? expiry::Reason() : !data.empty() ? data : expiry::Incompatible();
	const std::string vs = NameOf(a) + " vs " + NameOf(b);
	const std::string wait = place >= 2 ? (place == 2 ? " You play the winner." : " You're #" + std::to_string(place - 1) + " in line.") : "";
	view.status = !r.open && !notice.empty()      ? notice
	              : !r.open && !g_closed.empty()  ? "The room closed: " + g_closed + "."
	              : !r.open                       ? "Host a room, browse the public ones, or paste a code to join."
	              : r.me < 0                      ? std::string("Joining the room (") + NetStatus() + ")"
	              : r.Playing()                   ? std::string("Match set: starting Versus.")
	              : r.started                     ? vs + " is on." + wait
	              : a < 0 || b < 0                ? std::string(r.host ? "Waiting for players: share the code." : "Waiting for another player.")
	              : place == 0 || place == 1      ? "You play " + NameOf(place == 0 ? b : a) + " next. Pick your team, then Ready."
	                                              : vs + " next." + wait;
	for (int i = 0; i < kMembers; ++i) {
		const Member& m = r.members[i];
		ui::Seat& seat = view.seats[i];
		seat.occupied = m.present;
		seat.local = r.open && i == r.me;
		seat.ready = m.ready;
		seat.name = m.name;
		seat.mismatch = seat.local ? "" : Mismatch(m.fingerprint);
		seat.pick = m.pick;
		const int at = r.Place(i);
		std::string role = !m.present ? "" : r.started && (i == a || i == b) ? "Playing" : at == 0 || at == 1 ? "Plays next"
		                                     : at > 1 ? "In line, #" + std::to_string(at - 1) : "";
		if (m.streak > 0) role += (role.empty() ? "" : " \xC2\xB7 ") + std::to_string(m.streak) + (m.streak > 1 ? " wins in a row" : " win");
		seat.connection = role;
	}
	view.isPublic = r.listed;
	view.delay = g_roomDelay;
	view.version = Version();
	view.rooms = ListedRoomsNow(view.listing);
	return view;
}

std::vector<ui::ListedRoom> ListedRoomsNow(bool& listing) {
	std::vector<std::string> lines;
	listing = !NetRoomList(lines);
	std::vector<ui::ListedRoom> rooms;
	for (const std::string& line : lines) {
		ui::ListedRoom room;
		char code[16] = {}, version[40] = {};
		int name = static_cast<int>(line.size());
		if (sscanf_s(line.c_str(), "%15s %d/%d %*d %39s %n", code, static_cast<unsigned>(sizeof code), &room.players, &room.capacity, version,
		             static_cast<unsigned>(sizeof version), &name) < 4)
			continue;
		room.code = code;
		room.version = version;
		room.name = line.substr(name);
		rooms.push_back(room);
	}
	return rooms;
}

const std::string& RoomVersion() { return Version(); }
const std::string& RoomFingerprint() { return Fingerprint(); }
const std::string& RoomDataTarget() { return Names().target; }
const std::string& RoomDataUpdate() { return Names().update; }

void RoomHandle(const std::vector<ui::Action>& actions) {
	for (const ui::Action& a : actions) {
		Member& me = g_room.Self();
		switch (a.kind) {
		case ui::Action::Kind::CopyTicket:
			if (!g_room.open) Open(true, "");
			break;
		case ui::Action::Kind::PasteTicket:
			if (!a.text.empty()) Open(false, a.text);
			break;
		case ui::Action::Kind::SetPick:
			if (!g_room.open || g_room.Playing()) break;
			me.pick = a.pick;
			me.ready = false;
			if (g_room.host) g_room.dirty = true;
			else if (g_room.me >= 0) SendSelf();
			break;
		case ui::Action::Kind::Ready:
			if (!g_room.open || g_room.Playing()) break;
			me.ready = a.ready;
			if (g_room.host) g_room.dirty = true;
			else if (g_room.me >= 0) Send(std::string("ready ") + (me.ready ? "1" : "0"));
			break;
		case ui::Action::Kind::SetStage:
			if (!g_room.host || g_room.started) break;
			g_room.stage = a.text.find('/') == std::string::npos ? a.text + "/0" : a.text;
			g_room.dirty = true;
			break;
		case ui::Action::Kind::Close:
			CloseRoomOverlay();
			break;
		case ui::Action::Kind::Browse:
			NetListRooms();
			break;
		case ui::Action::Kind::SetPublic:
			if (!g_room.host) break;
			g_room.listed = a.ready;
			NetPublic(g_room.listed ? Version() + " " + me.name : "");
			Log("room: %s", g_room.listed ? "public" : "private");
			break;
		case ui::Action::Kind::SetDelay:
			g_roomDelay = a.delay;
			Log("room: input delay %s", a.delay ? std::to_string(a.delay).c_str() : "auto");
			break;
		case ui::Action::Kind::Stand: // standing up leaves the room, back to Host / Paste ticket
			if (g_room.Playing()) break;
			NetLeave();
			ForceMatch(nullptr, nullptr, false); // a result screen's menu is this player's again
			g_room = {};
			break;
		case ui::Action::Kind::Start:
		case ui::Action::Kind::SetRules:
			break; // game rules; a match starts when its two players are ready
		}
	}
	TryStart();
}

} // namespace sfxt
