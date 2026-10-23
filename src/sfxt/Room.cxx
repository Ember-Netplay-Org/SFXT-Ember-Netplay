// The SFxT room, phase 1: see Room.hxx. Messages are text lines over the bridge's
// reliable stream (PeerSend / PeerReceive), version 1:
//   hello 1 <fingerprint> <name>   both, on connect: who you are, what game data you run
//   pick <fighter> <fighter>       your team (point, partner), "RYU/costume/colour"
//   ready 0|1                      your ready flag (a new pick clears it)
//   stage <CODE/floor>             host: the stage
//   start <p0,p1,p2,p3> <stage>    host: the final match; both force it into Versus
#include "Room.hxx"

#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>

#include "Sfxt.hxx"

namespace sfxt {
namespace {

constexpr int kProtocol = 1;

struct Member {
	bool present = false, ready = false;
	std::string name, fingerprint;
	ui::Pick pick;
};

struct Room {
	bool open = false, host = false, started = false;
	Member seats[2];
	std::string stage = "UWZ/0";
	int Local() const { return host ? 0 : 1; }
	int Remote() const { return host ? 1 : 0; }
} g_room;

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

// The gameplay data both peers must share (Fix v1.1 costume-fix is canonical), as
// "const.lua=<hash>;const00.lua=<hash>;arcade_const.lua=<hash>". The game build is
// not part of it: every listed build runs the same 2013 code.
const std::string& Fingerprint() {
	static std::string fingerprint = [] {
		char dir[MAX_PATH];
		GetModuleFileNameA(nullptr, dir, MAX_PATH);
		if (char* slash = strrchr(dir, '\\')) slash[1] = 0;
		std::string out;
		for (const char* file : {"const.lua", "const00.lua", "arcade_const.lua"}) {
			char path[MAX_PATH], part[64];
			sprintf_s(path, "%spatch\\CMN\\boot\\game\\%s", dir, file);
			sprintf_s(part, "%s%s=%016llx", out.empty() ? "" : ";", file, HashFile(path));
			out += part;
		}
		return out;
	}();
	return fingerprint;
}

// The files whose hashes differ, for the seat's warning; empty when compatible.
std::string Mismatch(const std::string& theirs) {
	if (theirs.empty() || theirs == Fingerprint()) return {};
	std::string files;
	std::istringstream mine(Fingerprint()), other(theirs);
	for (std::string a, b; std::getline(mine, a, ';') && std::getline(other, b, ';');)
		if (a != b) files += (files.empty() ? "" : ", ") + a.substr(0, a.find('='));
	return "Different game data: " + (files.empty() ? std::string("unknown") : files);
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

void Send(const std::string& line) {
	PeerSend(line);
	Log("room: -> %s", line.c_str());
}

void SendSelf() {
	const Member& me = g_room.seats[g_room.Local()];
	Send("pick " + TeamText(me.pick));
	Send(std::string("ready ") + (me.ready ? "1" : "0"));
	if (g_room.host) Send("stage " + g_room.stage);
}

// Both peers force the same match into their next Versus.
void Apply(const std::string& picks, const std::string& stage) {
	ForceMatch(picks.c_str(), stage.c_str(), true);
	g_room.started = true;
}

void TryStart() {
	if (!g_room.host || g_room.started) return;
	const Member &a = g_room.seats[0], &b = g_room.seats[1];
	if (!a.present || !b.present || !a.ready || !b.ready || !Mismatch(b.fingerprint).empty()) return;
	std::string picks = FighterText(a.pick.team[0]) + "," + FighterText(a.pick.team[1]) + "," + FighterText(b.pick.team[0]) + "," +
	                    FighterText(b.pick.team[1]);
	Send("start " + picks + " " + g_room.stage);
	Apply(picks, g_room.stage);
}

void OnPeer(const std::string& line) {
	Log("room: <- %s", line.c_str());
	std::istringstream in(line);
	std::string verb;
	in >> verb;
	Member& peer = g_room.seats[g_room.Remote()];
	if (verb == "hello") {
		int version = 0;
		in >> version >> peer.fingerprint;
		std::getline(in >> std::ws, peer.name);
		peer.present = true;
		if (version != kProtocol) peer.fingerprint = "protocol " + std::to_string(version);
		SendSelf();
	} else if (verb == "pick") {
		std::string a, b;
		in >> a >> b;
		peer.pick.team[0] = ParseFighter(a);
		peer.pick.team[1] = ParseFighter(b);
		peer.ready = false;
	} else if (verb == "ready") {
		int ready = 0;
		in >> ready;
		peer.ready = ready != 0;
	} else if (verb == "stage" && !g_room.host) {
		in >> g_room.stage;
	} else if (verb == "start" && !g_room.host) {
		std::string picks, stage;
		in >> picks >> stage;
		g_room.stage = stage;
		Apply(picks, stage);
	}
	TryStart();
}

void Open(bool host, const std::string& ticket) {
	g_room = {};
	g_room.open = true;
	g_room.host = host;
	Member& me = g_room.seats[g_room.Local()];
	me.present = true;
	const char* name = getenv("SFXT_NAME");
	me.name = name ? name : host ? "Player 1" : "Player 2";
	me.fingerprint = Fingerprint();
	me.pick.team[0].chara = host ? "RYU" : "KAZ";
	me.pick.team[1].chara = host ? "KEN" : "JIN";
	if (host) NetHost();
	else NetJoin(ticket.c_str());
	// The bridge holds this until the peer connects, then it is the first line it reads.
	Send("hello " + std::to_string(kProtocol) + " " + Fingerprint() + " " + me.name);
	Log("room: %s, fingerprint %s", host ? "hosting" : "joining", Fingerprint().c_str());
}

// Unattended runs (two-peer self-test): SFXT_ROOM=host or join:<ticket> opens the
// room once the game is up, and readies as soon as the other player is there.
void AutoRoom() {
	static const char* mode = getenv("SFXT_ROOM");
	static int frames;
	if (!mode) return;
	if (!g_room.open) {
		if (++frames < 2400) return; // past boot loading (the asset integrity check has failed when the room started during it)
		if (!strcmp(mode, "host")) Open(true, "");
		else if (!strncmp(mode, "join:", 5)) Open(false, mode + 5);
		else mode = nullptr;
		return;
	}
	Member& me = g_room.seats[g_room.Local()];
	if (!me.ready && !g_room.started && g_room.seats[g_room.Remote()].present) {
		me.ready = true;
		Send("ready 1");
		TryStart();
	}
}

} // namespace

void RoomPump() {
	for (std::string line; PeerReceive(line);) OnPeer(line);
	AutoRoom();
}

const std::vector<std::string>& RoomStages() {
	static const std::vector<std::string> stages = {"UWZ", "JUR", "ELV", "DET", "HFP", "BFU", "MAD", "MSR", "ANT", "PDB"};
	return stages;
}

ui::RoomView RoomViewNow() {
	ui::RoomView view;
	view.isHost = g_room.host;
	view.ticket = g_room.open ? NetTicket() : "";
	view.stage = g_room.stage;
	view.phase = g_room.started ? ui::Phase::Starting : ui::Phase::Lobby;
	view.status = !g_room.open                      ? "Host a room, or paste a ticket to join."
	              : g_room.started                  ? "Match set: open Versus on both PCs."
	              : !g_room.seats[g_room.Remote()].present ? std::string("Waiting for the other player (") + NetStatus() + ")"
	                                                : "Pick your team, then Ready.";
	for (int i = 0; i < 2; ++i) {
		const Member& m = g_room.seats[i];
		ui::Seat& seat = view.seats[i];
		seat.occupied = m.present;
		seat.local = g_room.open && i == g_room.Local();
		seat.ready = m.ready;
		seat.name = m.name;
		seat.connection = seat.local ? "" : NetStatus();
		seat.mismatch = seat.local ? "" : Mismatch(m.fingerprint);
		seat.pick = m.pick;
	}
	view.seats[2].locked = view.seats[3].locked = true;
	return view;
}

void RoomHandle(const std::vector<ui::Action>& actions) {
	for (const ui::Action& a : actions) {
		Member& me = g_room.seats[g_room.Local()];
		switch (a.kind) {
		case ui::Action::Kind::CopyTicket:
			if (!g_room.open) Open(true, "");
			break;
		case ui::Action::Kind::PasteTicket:
			if (!a.text.empty()) Open(false, a.text);
			break;
		case ui::Action::Kind::SetPick:
			if (!g_room.open || g_room.started) break;
			me.pick = a.pick;
			me.ready = false;
			Send("pick " + TeamText(me.pick));
			Send("ready 0");
			break;
		case ui::Action::Kind::Ready:
			if (!g_room.open || g_room.started) break;
			me.ready = a.ready;
			Send(std::string("ready ") + (me.ready ? "1" : "0"));
			break;
		case ui::Action::Kind::SetStage:
			if (!g_room.host || g_room.started) break;
			g_room.stage = a.text.find('/') == std::string::npos ? a.text + "/0" : a.text;
			Send("stage " + g_room.stage);
			break;
		case ui::Action::Kind::Start:
		case ui::Action::Kind::Sit:
		case ui::Action::Kind::Stand:
		case ui::Action::Kind::SetRules:
			break; // phase 1: fixed seats, game rules, start when both are ready
		}
	}
	TryStart();
}

} // namespace sfxt
