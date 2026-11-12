// The sidecar's online-battle GGPO session (BUILD_PLAN SC2), end to end in one process and without the game: 2 to 4
// machines plus up to 2 spectators, each a member of a room with its own seat and port base B, run the chain the
// sidecar runs for an online battle:
//   BattleNet (bslots over an in-memory line bus) -> the I8 plan -> LayoutSession (I4 ports) -> NetSession (GGPO)
// and play frames on synthetic state. Between the instances sits a stand-in for the bridges with I4's loopback ports:
// instance n's bridge binds B_n+10+s for every seat s it talks to; what instance n's GGPO (B_n+9) sends there goes,
// through the I7 impairment of link (seat n -> s) (GG1's impair.hxx), to instance s's B_s+9 from B_s+10+n, so GGPO
// sees every peer at the address its layout named. A wrong port in a layout shows as a session that never runs.
//
//   SfxtNetSessionMeshTest --machines N(2..4) [--spectators S(0..2)] [--delay d] [--default-link oneway,jitter,loss%]
//                          [--link i-j:oneway,jitter,loss%[,at+len]]... [--frames F=600] [--seed X=1] [--high-bits]
//                          [--drop node@frame] [--expect-rollbacks] [--result-at R [--legacy-end | --legacy-node n]]
//                          [--stall node@ms[s]]
//                          [--start-late node@ms]... [--no-start-gate] [--intro-ms M=500] [--max-depth D] [--max-skew F]
//                          [--min-skew F] [--drop-first-input] [--expect-aligned]
//
// Nodes: 0..N-1 are the fighting machines, then the spectators; --link and --drop name nodes. The seats and masks are
// chosen so that seat order, node order and GGPO player order all differ (the plan sorts machines by their lowest slot).
// The state digest mixes every slot's pad as NetSession::SynchronizeInput hands it back (UnpackSlotPads), so a packing
// or wiring bug shows as a digest that differs from the oracle; --high-bits sets local pad bits above 16, which must
// not reach the simulation (each slot, local ones included, comes from the synchronised input). --drop closes a node's
// session at a frame: a fighter's loss must reach every other fighter as that seat's fighter loss (the sidecar then
// ends the battle), a spectator's must reach the host as a spectator loss while the battle goes on.
// --result-at R: the battle's result is decided in frame R's state (the stand-in for the time state's matches played)
// and every node runs the sidecar's teardown (net::BattleTeardown, I8 bdone over the line bus): each must stop
// stepping at frame R + kFinalLag with the oracle's digest at frame R (final there), say bdone, keep adding zero input
// and advancing GGPO frames without simulating (a fighter; a spectator only idles), and close once every other member
// has passed the result, with no disconnect anywhere and the last stop soon after the first (nobody left holding).
// --legacy-end is the old end for comparison: each fighter steps on through its own outro (node n: 90 (n + 1) frames
// more) and closes there, and a node still stepping is left holding (a run that must fail).
// --legacy-node n: a mixed build, fighter node n on the old end (an older sidecar: no teardown, ignores bdone) and the
// rest on the teardown. The legacy node must step its whole outro past E (the others' zero input keeps GGPO going for
// it) and close at its own end, and no node may lose a peer before its own end; the others close once it is gone.
// --stall n@ms (with --result-at): fighter node n, 4 frames before its stop, steps nothing for ms (a member behind the
// others, whose game thread is busy elsewhere) while its GGPO still idles; with a trailing s it is silent too (no idle,
// as a game thread held outside the battle). The others have stopped meanwhile: each must wait for it as long as GGPO
// hears it (TEARDOWN2: the host closed on a 10 s grace from its stop and the lagging guest never reached its result),
// so every node still closes on AllDone, with no disconnect.
// What these rows cannot show: in the sidecar every wait also ends when that machine's battle System ends (its outro
// is over; EndOnlineNet closes the session "with the battle, before every member passed the result"). The mesh has no
// System end, so here only the teardown's own ends (AllDone, Grace, Limit) close a session.
// --start-late node@ms: that fighter steps its first frame ms after the others (its FIGHT comes later: a slower load, a
// later synchronisation), as the sidecar steps GGPO from its own FIGHT. Every fighter runs the sidecar's start gate
// (net::StartGate: hold the second frame until every remote fighter's first input is in and one one-way trip has
// passed), unless --no-start-gate (the old start, for comparison: the early fighter runs into the prediction limit and
// stays ahead). --max-skew F: from the tick every fighter has stepped its first frame, no two fighters' frame counts
// differ by more than F at the end of a tick (the test steps every node on one clock, so this is the real rift, which no
// pacer here repays); --min-skew F: they do at some tick (the control row without the gate). --intro-ms M: the sessions
// idle M ms between synchronising and the first FIGHT, as the sidecar's do through the intro (GGPO's round trip is
// known by then). --max-depth D: no fighter rolls back deeper than D (TEST_PLAN §4.3's bound for the cell).
// --drop-first-input: each fighter-to-fighter link drops the first GGPO Input message that carries input (the first
// frame's; the empty Input resends and the quality reports and keepalives of the intro pass), as a lost first input.
// --expect-aligned: every fighter's start gate opens on the inputs (Aligned), none on its timeout.
// Exit 0 when the run passed. One JSON line goes to stdout.
#define NOMINMAX
#include <winsock2.h>
#include <windows.h>
#include <mmsystem.h>

#include <ggponet.h>

#include "NetSession.hxx"
#include "impair.hxx"
#include "net/BattleNet.hxx"
#include "net/SessionLayout.hxx"
#include "net/StartGate.hxx"
#include "net/WorstRift.hxx"
#include "test_support.hxx"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace imp = sfxt::impair;
namespace net = sfxt::net;
using Clock = std::chrono::steady_clock;

namespace {

constexpr int kMaxMachines = net::kMaxMachines;
constexpr int kMaxSpectators = 2;
constexpr int kMaxNodes = kMaxMachines + kMaxSpectators;
static_assert(kMaxNodes <= net::kMaxSeats, "one seat per node");
constexpr uint64_t kFnvOffset = 1469598103934665603ull;
constexpr uint64_t kFnvPrime = 1099511628211ull;
// A dropped peer is noticed within this (the sidecar uses 10 s; the test does not wait that long).
constexpr int kDropTimeoutMs = 2000;
constexpr int kHold = 4;

// Seats and masks per machine count: seat order != node order != player order. Spectators take the lowest free seats.
struct Shape {
	std::array<int, kMaxMachines> seats;
	std::array<uint32_t, kMaxMachines> masks;
};
constexpr Shape kShapes[] = {
	{{5, 0}, {0xC, 0x3}},                 // 2 machines, two local pairs: player 1 is seat 0
	{{3, 0, 5}, {0x8, 0x3, 0x4}},         // 3 machines, one pair
	{{5, 0, 3, 1}, {0x8, 0x1, 0x4, 0x2}}, // 4 machines, one slot each
};

struct LinkArg {
	int from = 0, to = 0;
	std::string spec;
};

struct Options {
	int machines = 2, spectators = 0, delay = net::kAutoDelayMin, frames = 600;
	uint64_t seed = 1;
	bool highBits = false, expectRollbacks = false, legacyEnd = false;
	int resultAt = -1; // the frame whose state counts the match (-1: no teardown)
	int legacyNode = -1; // --legacy-node: the one fighter on the old end
	std::string defaultLink;
	std::vector<LinkArg> links;
	int dropNode = -1, dropFrame = 0;
	int stallNode = -1, stallMs = 0; // --stall
	bool stallSilent = false;
	std::array<int, kMaxMachines> startLateMs{}; // --start-late: per fighting node
	bool startGate = true;
	int introMs = 500; // --intro-ms: the sessions idle this long after synchronising, before the first FIGHT
	int maxDepth = -1, maxSkew = -1, minSkew = -1; // -1: not checked
	bool dropFirstInput = false, expectAligned = false;
};

[[noreturn]] void Usage(const std::string& why) {
	std::fprintf(stderr,
		"SfxtNetSessionMeshTest: %s\n"
		"usage: SfxtNetSessionMeshTest --machines N [--spectators S] [--delay d] [--default-link oneway,jitter,loss%%]\n"
		"       [--link i-j:oneway,jitter,loss%%[,at+len]]... [--frames F] [--seed X] [--high-bits] [--drop node@frame]\n"
		"       [--expect-rollbacks] [--result-at R [--legacy-end | --legacy-node n]] [--stall node@ms[s]]\n"
		"       [--start-late node@ms]... [--no-start-gate] [--intro-ms M] [--max-depth D] [--max-skew F] [--min-skew F]\n"
		"       [--drop-first-input] [--expect-aligned]\n",
		why.c_str());
	std::exit(2);
}

int IntArg(std::string_view flag, std::string_view value, int lo, int hi) {
	int v = 0;
	if (value.empty() || value.size() > 9) Usage(std::string(flag) + ": '" + std::string(value) + "' is not a number");
	for (char c : value) {
		if (c < '0' || c > '9') Usage(std::string(flag) + ": '" + std::string(value) + "' is not a number");
		v = v * 10 + (c - '0');
	}
	if (v < lo || v > hi) Usage(std::string(flag) + ": " + std::to_string(v) + " not in " + std::to_string(lo) + ".." + std::to_string(hi));
	return v;
}

Options ParseOptions(int argc, char** argv) {
	Options o;
	for (int i = 1; i < argc; ++i) {
		const std::string_view flag = argv[i];
		const auto value = [&]() -> std::string_view {
			if (i + 1 >= argc) Usage(std::string(flag) + " needs a value");
			return argv[++i];
		};
		if (flag == "--machines") o.machines = IntArg(flag, value(), 2, kMaxMachines);
		else if (flag == "--spectators") o.spectators = IntArg(flag, value(), 0, kMaxSpectators);
		else if (flag == "--delay") o.delay = IntArg(flag, value(), 0, net::kMaxDelayOverride);
		else if (flag == "--frames") o.frames = IntArg(flag, value(), 1, 36000);
		else if (flag == "--seed") o.seed = static_cast<uint64_t>(IntArg(flag, value(), 0, 0x7FFFFFFF));
		else if (flag == "--high-bits") o.highBits = true;
		else if (flag == "--expect-rollbacks") o.expectRollbacks = true;
		else if (flag == "--result-at") o.resultAt = IntArg(flag, value(), 1, 30000);
		else if (flag == "--legacy-end") o.legacyEnd = true;
		else if (flag == "--legacy-node") o.legacyNode = IntArg(flag, value(), 0, kMaxMachines - 1);
		else if (flag == "--default-link") o.defaultLink = value();
		else if (flag == "--link") {
			const std::string_view v = value();
			const size_t dash = v.find('-'), colon = v.find(':');
			if (dash == std::string_view::npos || colon == std::string_view::npos || dash > colon) Usage("--link: '" + std::string(v) + "'");
			o.links.push_back({IntArg(flag, v.substr(0, dash), 0, kMaxNodes - 1), IntArg(flag, v.substr(dash + 1, colon - dash - 1), 0, kMaxNodes - 1),
			                   std::string(v.substr(colon + 1))});
		} else if (flag == "--drop") {
			const std::string_view v = value();
			const size_t at = v.find('@');
			if (at == std::string_view::npos) Usage("--drop: '" + std::string(v) + "' is not node@frame");
			o.dropNode = IntArg(flag, v.substr(0, at), 0, kMaxNodes - 1);
			o.dropFrame = IntArg(flag, v.substr(at + 1), 1, 36000);
		} else if (flag == "--stall") {
			std::string_view v = value();
			const size_t at = v.find('@');
			if (at == std::string_view::npos) Usage("--stall: '" + std::string(v) + "' is not node@ms[s]");
			o.stallNode = IntArg(flag, v.substr(0, at), 0, kMaxNodes - 1);
			v = v.substr(at + 1);
			if (!v.empty() && v.back() == 's') {
				o.stallSilent = true;
				v.remove_suffix(1);
			}
			o.stallMs = IntArg(flag, v, 1, 60000);
		} else if (flag == "--start-late") {
			const std::string_view v = value();
			const size_t at = v.find('@');
			if (at == std::string_view::npos) Usage("--start-late: '" + std::string(v) + "' is not node@ms");
			o.startLateMs[IntArg(flag, v.substr(0, at), 0, kMaxMachines - 1)] = IntArg(flag, v.substr(at + 1), 0, 10000);
		} else if (flag == "--no-start-gate") o.startGate = false;
		else if (flag == "--intro-ms") o.introMs = IntArg(flag, value(), 0, 10000);
		else if (flag == "--max-depth") o.maxDepth = IntArg(flag, value(), 0, GGPO_MAX_PREDICTION_FRAMES);
		else if (flag == "--max-skew") o.maxSkew = IntArg(flag, value(), 0, 1000);
		else if (flag == "--min-skew") o.minSkew = IntArg(flag, value(), 0, 1000);
		else if (flag == "--drop-first-input") o.dropFirstInput = true;
		else if (flag == "--expect-aligned") o.expectAligned = true;
		else Usage("unknown option '" + std::string(flag) + "'");
	}
	const int nodes = o.machines + o.spectators;
	for (const LinkArg& l : o.links)
		if (l.from >= nodes || l.to >= nodes || l.from == l.to) Usage("--link: not a link of this mesh");
	if (o.dropNode >= nodes) Usage("--drop: no such node");
	if (o.dropNode >= 0 && o.dropFrame >= o.frames) Usage("--drop: the frame must come before the last");
	if (o.legacyEnd && o.resultAt < 0) Usage("--legacy-end needs --result-at");
	if (o.legacyNode >= 0 && (o.resultAt < 0 || o.legacyEnd || o.dropNode >= 0)) Usage("--legacy-node needs --result-at, without --legacy-end or --drop");
	if (o.legacyNode >= o.machines) Usage("--legacy-node: not a fighting node");
	if (o.stallNode >= 0 && (o.resultAt < 0 || o.legacyEnd || o.legacyNode >= 0 || o.dropNode >= 0 || o.stallNode >= o.machines))
		Usage("--stall needs --result-at and a fighting node, without --legacy-end, --legacy-node or --drop");
	for (int i = o.machines; i < kMaxMachines; ++i)
		if (o.startLateMs[i]) Usage("--start-late: not a fighting node");
	if (o.expectAligned && !o.startGate) Usage("--expect-aligned needs the start gate");
	// The teardown run ends by itself; --frames is only its bound.
	if (o.resultAt >= 0) o.frames = (std::max)(o.frames, o.resultAt + static_cast<int>(net::kFinalLag) + 90 * kMaxNodes + 600);
	return o;
}

std::vector<std::string_view> SplitOn(std::string_view s, char sep) {
	std::vector<std::string_view> parts;
	for (size_t start = 0;;) {
		const size_t at = s.find(sep, start);
		parts.push_back(s.substr(start, at == std::string_view::npos ? std::string_view::npos : at - start));
		if (at == std::string_view::npos) return parts;
		start = at + 1;
	}
}

std::string RuleBody(std::string_view spec) {
	const std::vector<std::string_view> parts = SplitOn(spec, ',');
	if (parts.size() != 3 && parts.size() != 4) Usage("link '" + std::string(spec) + "' is not oneway,jitter,loss[,at+len]");
	std::string body = "delay=" + std::string(parts[0]) + ",jitter=" + std::string(parts[1]) + ",loss=" + std::string(parts[2]);
	if (parts.size() == 4) body += ",outage=" + std::string(parts[3]);
	return body;
}

struct State {
	int frame = 0;
	uint64_t digest = kFnvOffset;
};

struct Node {
	int index = 0, seat = -1, base = 0;
	bool spectator = false, dropped = false;
	bool legacy = false; // on the old end (--legacy-end: every node; --legacy-node: that one)
	uint32_t mask = 0;
	net::BattleNet lines;
	net::SessionLayout layout;
	sfxt::NetSession session;
	net::WorstRiftTracker rift;
	net::StartGate gate; // the sidecar's (NetplayFrame)
	State state;
	bool running = false;
	int loads = 0, replayed = 0, depth = 0, stalls = 0, riftSamples = 0, worstPing = -1;
	std::vector<sfxt::NetSession::Lost> lost;
	// --result-at: the teardown (lines.Teardown()). finished: stopped at the result (or, --legacy-end, at its outro's end).
	bool finished = false, closed = false;
	std::optional<net::BattleTeardown::CloseWhy> closeWhy;
	uint32_t stopFrame = 0, decidedFrame = 0;
	std::array<std::pair<int, uint64_t>, 128> digests{}; // the state's digest at the start of each frame, as last saved
	uint64_t decidedDigest = 0; // the digest at the decided frame, final at the stop
	Clock::time_point stoppedAt{}, closedAt{};
	int goneAfterResult = 0; // GGPO disconnects after its stop (not a peer lost)
int policyDrops = 0;     // spectators this host let go (SpectatorPolicy: too slow to synchronize, or a growing backlog)
	Clock::time_point stallUntil{}; // --stall: steps nothing (silent: no idle either) until then
	bool stalled = false;
};

Node* g_active;
Options g_options;

// A GGPO assertion fails the run (GGPO exits after the handler); without one the Windows build shows a message box and
// the run hangs until ctest's timeout.
void __cdecl OnGgpoAssert(const char* message) {
	std::fprintf(stderr, "mesh: GGPO assertion failed on node %d (frame %d%s): %s\n", g_active ? g_active->index : -1,
	             g_active ? g_active->state.frame : -1, g_active && g_active->finished ? ", finished" : "", message ? message : "?");
	std::fflush(stderr);
}

// The frame a legacy node closes at: the end of its own outro.
int LegacyEndFrame(const Node& n) { return g_options.resultAt + static_cast<int>(net::kFinalLag) + 90 * (n.index + 1); }

// The stand-in for the time state's matches played: 1 once the state has reached the result frame.
uint32_t MatchesPlayed(const State& state) { return g_options.resultAt >= 0 && state.frame >= g_options.resultAt ? 1u : 0u; }
uint32_t SlotPad(int frame, int slot, bool highBits) {
	const uint32_t r = static_cast<uint32_t>(imp::SplitMix64((static_cast<uint64_t>(frame / kHold) << 3) | static_cast<uint64_t>(slot)));
	// The game's pad words fit in 16 bits; a stray bit above them must not reach the simulation (PadPack.hxx).
	return highBits ? r | 0x80000000u | (1u << (16 + slot)) : r & net::kPadBits;
}

void Mix(State& state, const net::SlotPads& pads) {
	state.digest = (state.digest ^ static_cast<uint32_t>(state.frame)) * kFnvPrime;
	for (uint32_t pad : pads) state.digest = (state.digest ^ pad) * kFnvPrime;
	++state.frame;
}

// What every slot must read at every frame: its machine's pad from `delay` frames before, 16 bits.
State Oracle(const std::vector<Node>& nodes, int frames) {
	State oracle;
	for (int frame = 0; frame < frames; ++frame) {
		net::SlotPads pads{};
		for (const Node& n : nodes) {
			if (n.spectator) continue;
			for (int slot = 0; slot < net::kMaxSlots; ++slot)
				if (n.mask & (1u << slot)) pads[slot] = frame < g_options.delay ? 0 : SlotPad(frame - g_options.delay, slot, false);
		}
		Mix(oracle, pads);
	}
	return oracle;
}

bool __cdecl OnBegin(const char*) { return true; }
bool __cdecl OnSave(unsigned char** buffer, int* length, int* checksum, int frame) {
	// Past the stop a late input still replays frames while the session idles; as the sidecar, nothing is simulated then.
	CHECK(g_active->finished || g_active->state.frame == frame);
	if (!g_active->finished) {
		g_active->lines.Teardown().Record(static_cast<uint32_t>(frame), MatchesPlayed(g_active->state));
		g_active->digests[frame % g_active->digests.size()] = {frame, g_active->state.digest};
	}
	*buffer = static_cast<unsigned char*>(std::malloc(sizeof(State)));
	CHECK(*buffer);
	std::memcpy(*buffer, &g_active->state, sizeof(State));
	*length = sizeof(State);
	*checksum = static_cast<int>(g_active->state.digest);
	return true;
}
bool __cdecl OnLoad(unsigned char* buffer, int length) {
	CHECK(length == sizeof(State));
	if (g_active->finished) return true;
	State saved;
	std::memcpy(&saved, buffer, sizeof saved);
	++g_active->loads;
	g_active->depth = std::max(g_active->depth, g_active->state.frame - saved.frame);
	g_active->state = saved;
	return true;
}
bool __cdecl OnLog(char*, unsigned char*, int) { return true; }
void __cdecl OnFree(void* buffer) { std::free(buffer); }

void Advance(Node& node) {
	net::SlotPads pads{};
	CHECK(node.session.SynchronizeInput(pads) == GGPO_OK);
	Mix(node.state, pads);
	CHECK(ggpo_advance_frame(node.session.Session()) == GGPO_OK);
}

bool __cdecl OnAdvance(int) {
	if (g_active->finished) {
		// As the sidecar's GgpoAdvance: the replayed frame's input is read, nothing is simulated with it. A rollback resets
		// GGPO's requested frame, and without a request the next confirmation discards inputs the session still asks for
		// (GGPO asserts; the mixed rows, whose older node keeps sending real input past the stop, hit it).
		net::SlotPads pads{};
		CHECK(g_active->session.SynchronizeInput(pads) == GGPO_OK);
		CHECK(ggpo_advance_frame(g_active->session.Session()) == GGPO_OK);
		return true;
	}
	++g_active->replayed;
	Advance(*g_active);
	return true;
}

bool __cdecl OnEvent(GGPOEvent* e) {
	g_active->session.OnEvent(*e, GetTickCount64()); // as the sidecar: the spectator policy hears the session
	if (e->code == GGPO_EVENTCODE_RUNNING) g_active->running = true;
	// As the sidecar: whether GGPO still hears each member, for the teardown's wait.
	if (e->code == GGPO_EVENTCODE_CONNECTION_INTERRUPTED)
		g_active->lines.Teardown().OnPeerQuiet(g_active->session.SeatOf(e->u.connection_interrupted.player), GetTickCount());
	if (e->code == GGPO_EVENTCODE_CONNECTION_RESUMED) g_active->lines.Teardown().OnPeerHeard(g_active->session.SeatOf(e->u.connection_resumed.player));
	if (e->code != GGPO_EVENTCODE_DISCONNECTED_FROM_PEER) return true;
	const sfxt::NetSession::Lost lost = g_active->session.OnDisconnected(e->u.disconnected.player);
	// As the sidecar: after the stop a member GGPO loses is gone from the teardown, not a peer lost mid-battle.
	if (g_active->finished && !g_active->legacy) {
		++g_active->goneAfterResult;
		g_active->lines.Teardown().OnPeerGone(lost.seat);
	} else {
		g_active->lost.push_back(lost);
		g_active->lines.Teardown().OnPeerGone(lost.seat); // as the sidecar: a member let go is not waited for
	}
	return true;
}

SOCKET Bind(int port) {
	SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
	CHECK(s != INVALID_SOCKET);
	sockaddr_in a{};
	a.sin_family = AF_INET;
	a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	a.sin_port = htons(static_cast<u_short>(port));
	if (bind(s, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0) {
		closesocket(s);
		return INVALID_SOCKET;
	}
	return s;
}

// The I4 ports of every instance: B+9 and B+10..B+15. A base where all of them are free for every node.
int FindPortBase(int nodes) {
	const int start = 20000 + static_cast<int>(GetCurrentProcessId() % 200) * 100;
	for (int attempt = 0; attempt < 60; ++attempt) {
		const int base = 20000 + (start - 20000 + attempt * 1700) % 38000;
		bool free = true;
		std::vector<SOCKET> held;
		for (int n = 0; n < nodes && free; ++n)
			for (int p = net::GgpoLocalPort(base + 100 * n); p <= net::RemoteEndpointPort(base + 100 * n, net::kMaxSeats - 1) && free; ++p) {
				const SOCKET s = Bind(p);
				free = s != INVALID_SOCKET;
				if (free) held.push_back(s);
			}
		for (SOCKET s : held) closesocket(s);
		if (free) return base;
	}
	Usage("no free port base for the I4 layout");
}

// The bridges' stand-in: one socket per (instance, seat it talks to) at B+10+seat, impairing at the origin (I7).
class Bridges {
public:
	explicit Bridges(std::vector<Node>& nodes) : nodes_(nodes) {
		for (auto& row : sockets_) row.fill(INVALID_SOCKET);
		for (Node& n : nodes) {
			std::string cfg;
			if (!g_options.defaultLink.empty()) cfg = "*:" + RuleBody(g_options.defaultLink);
			for (const LinkArg& l : g_options.links) {
				if (l.from != n.index) continue;
				if (!cfg.empty()) cfg += ';';
				cfg += std::to_string(nodes[l.to].seat) + ":" + RuleBody(l.spec);
			}
			std::string why;
			std::optional<imp::Config> config = imp::Parse(cfg, &why);
			if (!config) Usage("impairment '" + cfg + "': " + why);
			impairers_.emplace_back(std::move(*config), g_options.seed, imp::Arming::Manual);
		}
	}
	~Bridges() {
		for (auto& row : sockets_)
			for (SOCKET s : row)
				if (s != INVALID_SOCKET) closesocket(s);
	}
	Bridges(const Bridges&) = delete;
	Bridges& operator=(const Bridges&) = delete;

	// Binds the endpoints node n's layout reaches: its remote players, its spectators (host), its host (spectator).
	void BindFor(const Node& n) {
		std::vector<int> ports;
		for (const net::LayoutPlayer& p : n.layout.players)
			if (!p.local) ports.push_back(p.port);
		for (const net::LayoutSpectator& s : n.layout.spectators) ports.push_back(s.port);
		if (n.layout.role == net::SessionRole::Spectator) ports.push_back(n.layout.hostPort);
		for (int port : ports) {
			const int seat = port - n.base - net::kRemotePortOffset;
			CHECK(seat >= 0 && seat < net::kMaxSeats && seat != n.seat);
			CHECK(NodeOfSeat(seat) >= 0);
			SOCKET s = Bind(port);
			CHECK(s != INVALID_SOCKET);
			u_long nonblocking = 1;
			CHECK(ioctlsocket(s, FIONBIO, &nonblocking) == 0);
			sockets_[n.index][seat] = s;
		}
	}

	void Arm() {
		const uint64_t now = NowMs();
		for (const Node& a : nodes_)
			for (const Node& b : nodes_)
				if (sockets_[a.index][b.seat] != INVALID_SOCKET) impairers_[a.index].Arm(a.seat, b.seat, now);
	}

	void Pump() {
		const uint64_t now = NowMs();
		for (const Node& a : nodes_)
			for (int seat = 0; seat < net::kMaxSeats; ++seat)
				if (sockets_[a.index][seat] != INVALID_SOCKET) Receive(a, seat, now);
		for (size_t i = 0; i < pending_.size();) {
			Packet& p = pending_[i];
			if (p.dueMs > now) {
				++i;
				continue;
			}
			const Node& to = nodes_[p.toNode];
			const SOCKET from = sockets_[to.index][nodes_[p.fromNode].seat];
			// The far end has this socket too (its layout names the sender): GGPO then sees the address it was given.
			CHECK(from != INVALID_SOCKET);
			sockaddr_in target{};
			target.sin_family = AF_INET;
			target.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
			target.sin_port = htons(static_cast<u_short>(net::GgpoLocalPort(to.base)));
			sendto(from, p.bytes.data(), static_cast<int>(p.bytes.size()), 0, reinterpret_cast<sockaddr*>(&target), sizeof target);
			p = std::move(pending_.back());
			pending_.pop_back();
		}
	}

	uint64_t Dropped() const { return dropped_; }
	uint64_t Offered() const { return offered_; }
	int FirstInputsDropped() const { return firstInputsDropped_; }

private:
	struct Packet {
		uint64_t dueMs;
		int fromNode, toNode;
		std::vector<char> bytes;
	};

	static uint64_t NowMs() {
		static const Clock::time_point start = Clock::now();
		return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count());
	}

	// A GGPO Input message (UdpMsg, the pinned fork c88b667, packed: a 5-byte header whose type is byte 4, then the
	// input body, whose num_bits is the u16 at body offset 24) with input in it, not the empty resend of an idle link.
	static bool CarriesInput(const char* bytes, int length) {
		constexpr int kTypeAt = 4, kNumBitsAt = 5 + 24;
		constexpr uint8_t kInput = 3;
		if (length < kNumBitsAt + 2 || static_cast<uint8_t>(bytes[kTypeAt]) != kInput) return false;
		const unsigned numBits = static_cast<uint8_t>(bytes[kNumBitsAt]) | static_cast<uint8_t>(bytes[kNumBitsAt + 1]) << 8;
		return numBits > 0;
	}

	int NodeOfSeat(int seat) const {
		for (const Node& n : nodes_)
			if (n.seat == seat) return n.index;
		return -1;
	}

	void Receive(const Node& a, int seat, uint64_t now) {
		for (;;) {
			char bytes[4096];
			sockaddr_in source{};
			int size = sizeof source;
			const int length = recvfrom(sockets_[a.index][seat], bytes, sizeof bytes, 0, reinterpret_cast<sockaddr*>(&source), &size);
			if (length == SOCKET_ERROR) {
				const int error = WSAGetLastError();
				CHECK(error == WSAEWOULDBLOCK || error == WSAECONNRESET); // a reset: an ICMP from a session that closed
				if (error == WSAEWOULDBLOCK) return;
				continue;
			}
			// Only the instance's own GGPO socket sends to its bridge (I4): anything else is a layout bug.
			CHECK(ntohs(source.sin_port) == net::GgpoLocalPort(a.base));
			++offered_;
			const imp::Decision d = impairers_[a.index].Datagram(a.seat, seat, imp::DatagramClass::Ggpo, now);
			const int to = NodeOfSeat(seat);
			bool& firstInputGone = firstInputDropped_[a.index][seat];
			const bool firstInput = g_options.dropFirstInput && !firstInputGone && !a.spectator && !nodes_[to].spectator &&
			                        CarriesInput(bytes, length);
			if (firstInput) {
				firstInputGone = true;
				++firstInputsDropped_;
			}
			if (d.drop || firstInput) {
				++dropped_;
				continue;
			}
			pending_.push_back({d.dueMs, a.index, to, std::vector<char>(bytes, bytes + length)});
		}
	}

	std::vector<Node>& nodes_;
	std::array<std::array<SOCKET, net::kMaxSeats>, kMaxNodes> sockets_{};
	std::vector<imp::Impairer> impairers_;
	std::array<std::array<bool, net::kMaxSeats>, kMaxNodes> firstInputDropped_{}; // --drop-first-input, per link
	std::vector<Packet> pending_;
	uint64_t offered_ = 0, dropped_ = 0;
	int firstInputsDropped_ = 0;
};

// Every node's plan from the bslots lines, as the sidecars exchange them over EmberNet (in send order per sender).
void PlanTheBattle(std::vector<Node>& nodes) {
	std::vector<net::NetMember> members;
	uint32_t humans = 0;
	for (const Node& n : nodes) {
		members.push_back({n.seat, 1, true, 60});
		humans |= n.mask;
	}
	std::vector<std::deque<std::pair<int, std::string>>> inbox(nodes.size());
	auto send = [&](const Node& from, const std::string& line) {
		for (const Node& to : nodes)
			if (to.index != from.index) inbox[to.index].emplace_back(from.seat, line);
	};
	// Different battle counters per member: the sum key must still agree (the host's counter).
	for (Node& n : nodes) {
		n.lines.OnMembers(0, members);
		send(n, n.lines.Begin(0, n.seat, static_cast<uint32_t>(10 * n.index + 3), n.mask, humans));
	}
	for (Node& n : nodes)
		for (auto& [seat, line] : inbox[n.index]) CHECK(n.lines.OnLine(seat, line));
	std::optional<net::SumKey> key;
	for (Node& n : nodes) {
		const net::BattlePlan& plan = n.lines.Poll(1);
		CHECK(plan.state == net::PlanState::Ready);
		CHECK(n.lines.Key().has_value());
		if (key) CHECK(*n.lines.Key() == *key);
		key = n.lines.Key();
		n.layout = net::LayoutSession(plan, n.seat, n.base);
		CHECK(n.layout.role == (n.spectator ? net::SessionRole::Spectator : net::SessionRole::Player));
		CHECK_EQ(n.layout.numPlayers, g_options.machines);
	}
}

void OpenSessions(std::vector<Node>& nodes) {
	static GGPOSessionCallbacks callbacks{};
	callbacks.begin_game = OnBegin;
	callbacks.save_game_state = OnSave;
	callbacks.load_game_state = OnLoad;
	callbacks.log_game_state = OnLog;
	callbacks.free_buffer = OnFree;
	callbacks.advance_frame = OnAdvance;
	callbacks.on_event = OnEvent;
	sfxt::NetSession::Options options;
	options.delay = g_options.delay;
	options.disconnectTimeoutMs =
		g_options.dropNode >= 0 || g_options.legacyEnd || g_options.legacyNode >= 0 ? kDropTimeoutMs : net::kDisconnectTimeoutMs;
	// The GGPO host first (it must add its spectators before anyone synchronises), then the rest.
	std::vector<Node*> order;
	for (Node& n : nodes) order.push_back(&n);
	std::stable_sort(order.begin(), order.end(), [](const Node* a, const Node* b) { return a->layout.IsHost() > b->layout.IsHost(); });
	for (Node* n : order) {
		g_active = n;
		std::string why;
		if (n->session.Open(n->layout, callbacks, options, &why) != GGPO_OK) {
			std::fprintf(stderr, "node %d: %s\n", n->index, why.c_str());
			CHECK(false);
		}
		CHECK_EQ(n->session.Spectating(), n->spectator);
		// As the sidecar: the members GGPO talks to directly are waited for while it hears them; not on a spectator (GGPO
		// never says its host went quiet there, so the host keeps the grace from the stop).
		if (!n->spectator)
			for (int seat : n->session.LinkedSeats()) n->lines.Teardown().Link(seat);
		if (!n->spectator) CHECK_EQ(static_cast<int>(n->session.LiveRemoteHandles().size()), g_options.machines - 1);
	}
}

struct Played {
	bool synchronised = false;
	long long elapsedMs = 0;
	int ticks = 0;
	// --max-skew: the largest frame-count gap between two fighters at the end of a tick, from the tick every fighter had
	// stepped its first frame (-1: never measured), and the frame the leader was at then.
	int maxSkew = -1, maxSkewFrame = -1;
	Clock::time_point started{};
};

// The sidecars' lines (bdone) over EmberNet: in send order per sender, a little later than sent.
constexpr int kLineMs = 60;
struct PendingLine {
	Clock::time_point due;
	int toNode = 0, fromSeat = -1;
	std::string text;
};

// The sidecar's spectator plays one frame an update, two while it is far behind (net::SpectatorFramesThisUpdate).
Played Play(Bridges& bridges, std::vector<Node>& nodes) {
	const int frames = g_options.frames;
	auto poll = [&]() {
		bridges.Pump();
		for (Node& n : nodes) {
			if (n.dropped || n.closed) continue;
			if (g_options.stallSilent && n.stallUntil > Clock::now()) continue; // its game thread is held: no idle
			g_active = &n;
			CHECK(ggpo_idle(n.session.Session(), 0) == GGPO_OK);
			// As the sidecar, every update (also before RUNNING): the host lets a spectator go that holds the fighters up.
			if (!n.spectator)
				for (const int seat : n.session.DropSlowSpectators(GetTickCount64())) {
					++n.policyDrops;
					for (Node& s : nodes)
						if (s.spectator && s.seat == seat && !s.dropped) {
							g_active = &s;
							s.session.Close(); // it is let go: its GGPO ends with the link
							s.dropped = true;
						}
					g_active = &n;
				}
		}
	};
	auto live = [](const Node& n) { return !n.dropped; };
	std::deque<PendingLine> lines;
	auto deliver = [&]() {
		const Clock::time_point now = Clock::now();
		while (!lines.empty() && lines.front().due <= now) {
			CHECK(nodes[lines.front().toNode].lines.OnLine(lines.front().fromSeat, lines.front().text));
			lines.pop_front();
		}
	};
	// --result-at: the sidecar's NetplayFrame, before a step: its stop at the result (bdone to every other member), or,
	// on the old end, its close at its own outro's end. True when the node steps no more.
	auto stopHere = [&](Node& n) {
		if (g_options.resultAt < 0) return false;
		if (n.legacy) {
			if (n.state.frame < LegacyEndFrame(n)) return false;
			g_active = &n;
			n.session.Close();
			n.closed = n.finished = true;
			n.stopFrame = static_cast<uint32_t>(n.state.frame);
			n.stoppedAt = n.closedAt = Clock::now();
			return true;
		}
		if (n.state.frame == 0) return false;
		const std::optional<net::BattleTeardown::Stop> stop = n.lines.Teardown().Step(static_cast<uint32_t>(n.state.frame), GetTickCount());
		if (!stop) return false;
		n.finished = true;
		n.stopFrame = stop->frame;
		n.decidedFrame = stop->decided;
		const auto& at = n.digests[stop->decided % n.digests.size()];
		CHECK(at.first == static_cast<int>(stop->decided));
		n.decidedDigest = at.second;
		n.stoppedAt = Clock::now();
		const std::string text = net::FormatLine(n.lines.Teardown().DoneLine());
		for (const Node& to : nodes)
			if (to.index != n.index) lines.push_back({n.stoppedAt + std::chrono::milliseconds(kLineMs), to.index, n.seat, text});
		return true;
	};
	Played played;
	auto deadline = Clock::now() + std::chrono::seconds(20);
	while (Clock::now() < deadline && !std::all_of(nodes.begin(), nodes.end(), [](const Node& n) { return n.running || n.dropped; })) {
		poll();
		Sleep(1);
	}
	played.synchronised = std::all_of(nodes.begin(), nodes.end(), [](const Node& n) { return n.running || n.dropped; });
	if (!played.synchronised) return played;
	bridges.Arm();
	// The intro: the sidecar opens the session at the battle's plan and idles it through the intro, which runs locally, so
	// GGPO has measured its round trips (quality reports every 100 ms) by the first FIGHT.
	for (const auto intro = Clock::now() + std::chrono::milliseconds(g_options.introMs); Clock::now() < intro;) {
		poll();
		Sleep(1);
	}

	const auto done = [&]() {
		if (g_options.dropNode >= 0 && !nodes[g_options.dropNode].spectator && nodes[g_options.dropNode].dropped) {
			// A fighter dropped: the run is over once every other fighter has been told (and, when it was the GGPO host,
			// every spectator too).
			const bool host = nodes[g_options.dropNode].layout.IsHost();
			for (const Node& n : nodes)
				if ((!n.spectator || host) && !n.dropped && n.lost.empty()) return false;
			return true;
		}
		if (g_options.resultAt >= 0) return std::all_of(nodes.begin(), nodes.end(), [&](const Node& n) { return !live(n) || n.closed; });
		for (const Node& n : nodes)
			if (live(n) && n.state.frame < frames) return false;
		return true;
	};
	const Clock::time_point started = Clock::now();
	played.started = started;
	Clock::time_point next = started;
	deadline = started + std::chrono::milliseconds(static_cast<long long>(frames * 1000 / 60) + 30000);
	while (!done() && Clock::now() < deadline) {
		bridges.Pump();
		deliver();
		if (Clock::now() < next) {
			Sleep(1);
			continue;
		}
		const int tick = ++played.ticks;
		poll();
		for (Node& n : nodes) {
			if (n.dropped || n.closed || n.state.frame >= frames) continue;
			if (n.finished) {
				// Stopped at the result, as the sidecar's OnlineNetUpdate: a fighter adds zero input and advances GGPO's
				// frame without simulating (an older peer steps its outro on them), skipping a frame GGPO refuses; a
				// spectator only idles (poll). Until every other member has passed the result too, then close.
				g_active = &n;
				if (net::SlotPads pads{}; !n.spectator && GGPO_SUCCEEDED(n.session.AddLocalInput(net::SlotPads{})) &&
				                           GGPO_SUCCEEDED(n.session.SynchronizeInput(pads)))
					CHECK(ggpo_advance_frame(n.session.Session()) == GGPO_OK);
				if (const auto why = n.lines.Teardown().PollClose(GetTickCount())) {
					n.session.Close();
					n.closed = true;
					n.closeWhy = why;
					n.closedAt = Clock::now();
				}
				continue;
			}
			if (n.index == g_options.dropNode && n.state.frame >= g_options.dropFrame) {
				g_active = &n;
				n.session.Close();
				n.dropped = true;
				continue;
			}
			g_active = &n;
			if (n.spectator) {
				if (const auto lost = n.session.HostSilence(GetTickCount())) n.lost.push_back(*lost);
				for (int k = net::SpectatorFramesThisUpdate(n.session.SpectatorBacklog()); k > 0 && n.state.frame < frames; --k) {
					if (stopHere(n)) break;
					net::SlotPads pads{};
					const GGPOErrorCode r = n.session.SynchronizeInput(pads);
					if (r == GGPO_ERRORCODE_PREDICTION_THRESHOLD || r == GGPO_ERRORCODE_NOT_SYNCHRONIZED) break;
					CHECK(r == GGPO_OK);
					Mix(n.state, pads);
					CHECK(ggpo_advance_frame(n.session.Session()) == GGPO_OK);
					// A spectator saves no state: its count is taken from the frame it played (SpectatorCheckpoint).
					n.lines.Teardown().Record(static_cast<uint32_t>(n.state.frame), MatchesPlayed(n.state));
					n.digests[n.state.frame % n.digests.size()] = {n.state.frame, n.state.digest};
				}
				continue;
			}
			// --stall: 4 frames before its stop, this node steps nothing for a while (the others stop meanwhile).
			if (n.index == g_options.stallNode && !n.stalled && n.state.frame >= g_options.resultAt + static_cast<int>(net::kFinalLag) - 4) {
				n.stalled = true;
				n.stallUntil = Clock::now() + std::chrono::milliseconds(g_options.stallMs);
			}
			if (n.stallUntil > Clock::now()) continue;
			if (stopHere(n)) continue;
			// --start-late: this fighter's FIGHT has not come yet; its session idles meanwhile (poll).
			if (Clock::now() < started + std::chrono::milliseconds(g_options.startLateMs[n.index])) continue;
			// The sidecar's start gate, through its own call (NetplayFrame: NetSession::StartGateHolds): the second frame
			// waits for every remote fighter's first input and one one-way trip. No bridge ping here (-1).
			if (g_options.startGate && n.gate.Stepped() && !n.gate.Open()) {
				CHECK_EQ(n.state.frame, 1); // held right after the first
				// Two machines: a first input is in exactly when GGPO has confirmed a frame (Poll2Players). A tripwire for
				// FirstInputsIn's inversion of the fork's frame advantage, should a GGPO bump change it.
				if (g_options.machines == 2) {
					int confirmed = -1;
					CHECK(GGPO_SUCCEEDED(ggpo_get_last_confirmed_frame(n.session.Session(), &confirmed)));
					CHECK(n.session.FirstInputsIn(1) == (confirmed >= 0));
				}
				if (n.session.StartGateHolds(n.gate, net::GateNowMs(), -1)) continue;
			}
			net::SlotPads local{};
			for (int slot = 0; slot < net::kMaxSlots; ++slot) local[slot] = SlotPad(n.state.frame, slot, g_options.highBits);
			uint32_t packed = 0;
			const GGPOErrorCode r = n.session.AddLocalInput(local, &packed);
			CHECK(packed == net::PackMachineInput(n.mask, local));
			if (r == GGPO_ERRORCODE_PREDICTION_THRESHOLD) {
				++n.stalls;
				continue;
			}
			CHECK(r == GGPO_OK);
			Advance(n);
			n.gate.OnStepped(net::GateNowMs());
			// The sidecar's pacer input: the worst rift over the live remote fighters.
			const net::WorstRiftTracker::Step step = n.rift.Update(n.session.LiveRemoteHandles(), n.session.RiftSamples());
			if (step.worst) ++n.riftSamples;
		}
		// The rift between the fighters, while every one of them is still stepping the battle.
		{
			int lo = INT_MAX, hi = INT_MIN;
			bool measured = true;
			for (const Node& n : nodes) {
				if (n.spectator) continue;
				measured = measured && n.gate.Stepped() && !n.dropped && !n.finished && n.state.frame < frames;
				lo = std::min(lo, n.state.frame);
				hi = std::max(hi, n.state.frame);
			}
			if (measured && hi - lo > played.maxSkew) played.maxSkew = hi - lo, played.maxSkewFrame = hi;
		}
		if (tick % 60 == 0)
			for (Node& n : nodes)
				if (!n.spectator && !n.dropped) n.worstPing = std::max(n.worstPing, n.session.WorstPingMs());
		poll();
		next += std::chrono::nanoseconds(16666667);
		if (next < Clock::now()) next = Clock::now();
	}
	played.elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - started).count();
	// Let the last frames confirm (and a spectator drain its backlog). A teardown run has closed every session.
	for (auto until = Clock::now() + std::chrono::seconds(g_options.resultAt >= 0 ? 0 : 3); Clock::now() < until;) {
		poll();
		Sleep(1);
	}
	return played;
}

nlohmann::json Judge(const std::vector<Node>& nodes, const Played& played, const Bridges& bridges) {
	std::vector<std::string> failures;
	const auto fail = [&](std::string why) { failures.push_back(std::move(why)); };
	if (!played.synchronised) fail("the sessions did not synchronise in 20 s (an I4 port is wrong?)");
	const State oracle = Oracle(nodes, g_options.frames);
	const bool fighterDropped = g_options.dropNode >= 0 && !nodes[g_options.dropNode].spectator;
	int loads = 0;
	nlohmann::json report = nlohmann::json::array();
	// --result-at: every node stops at the result's final frame, on the oracle's state there.
	const bool teardown = g_options.resultAt >= 0 && !fighterDropped;
	const bool mixed = g_options.legacyNode >= 0;
	const int stopFrame = g_options.resultAt + static_cast<int>(net::kFinalLag);
	const int stallMs = g_options.stallNode >= 0 ? g_options.stallMs : 0; // --stall: that node stops that much later
	// The frames after the result run on predictions nobody corrects (the game ignores inputs there); the result's frame
	// itself is final on every member at the stop.
	const State atResult = teardown ? Oracle(nodes, g_options.resultAt) : State{};
	std::optional<Clock::time_point> firstStop, lastStop;
	for (const Node& n : nodes) {
		const std::string who = (n.spectator ? "spectator node " : "node ") + std::to_string(n.index) + " (seat " + std::to_string(n.seat) + ")";
		loads += n.loads;
		report.push_back({{"node", n.index}, {"seat", n.seat}, {"base", n.base}, {"mask", n.mask}, {"spectator", n.spectator},
		                  {"frames", n.state.frame}, {"digest", std::to_string(n.state.digest)}, {"loads", n.loads},
		                  {"replayed", n.replayed}, {"depth", n.depth}, {"stalls", n.stalls}, {"rift_samples", n.riftSamples},
		                  {"worst_ping_ms", n.worstPing}, {"lost", n.lost.size()}, {"policy_drops", n.policyDrops}, {"dropped", n.dropped}, {"stop_frame", n.stopFrame},
		                  {"stopped_ms", n.finished ? std::chrono::duration_cast<std::chrono::milliseconds>(n.stoppedAt - played.started).count() : -1},
		                  {"closed_ms", n.closed ? std::chrono::duration_cast<std::chrono::milliseconds>(n.closedAt - played.started).count() : -1},
		                  {"close", n.closeWhy ? net::CloseWhyName(*n.closeWhy) : "none"},
		                  {"gone_after_result", n.goneAfterResult}, {"start_late_ms", n.spectator ? 0 : g_options.startLateMs[n.index]},
		                  {"gate_held", n.gate.Held()}, {"gate_opened_ms", n.gate.Open() ? static_cast<int>(n.gate.OpenedAfterMs()) : -1},
		                  {"gate_oneway_ms", static_cast<int>(n.gate.OneWayMsAtOpen())},
		                  {"gate", n.gate.Opened() == net::StartGate::Why::Aligned ? "aligned" : n.gate.Opened() == net::StartGate::Why::TimedOut ? "timed out" : "closed"}});
		if (n.depth > GGPO_MAX_PREDICTION_FRAMES) fail(who + " rolled back " + std::to_string(n.depth) + " frames");
		else if (g_options.maxDepth >= 0 && n.depth > g_options.maxDepth)
			fail(who + " rolled back " + std::to_string(n.depth) + " frames, over the cell's bound " + std::to_string(g_options.maxDepth));
		if (!n.spectator && g_options.startGate && n.gate.Stepped() && !n.gate.Open() && !n.dropped && !n.finished)
			fail(who + " never opened its start gate");
		if (!n.spectator && g_options.expectAligned && n.gate.Opened() == net::StartGate::Why::TimedOut)
			fail(who + "'s start gate timed out instead of opening on the first inputs");
		if (n.dropped) continue;
		if (fighterDropped) {
			const Node& gone = nodes[g_options.dropNode];
			// A spectator of another host may be served on (the sidecar ends the battle for all on a fighter loss); the
			// host's own spectators must notice it is gone, by GGPO's event or by its silence (HostSilence).
			if (n.spectator && !gone.layout.IsHost()) continue;
			bool told = false;
			for (const auto& l : n.lost) told = told || (l.seat == gone.seat && l.fighter && !l.spectator);
			if (!told) fail(who + " was not told seat " + std::to_string(gone.seat) + " (a fighter) was lost");
			continue;
		}
		if (teardown) {
			if (!n.finished) {
				fail(who + " never stopped at the result (frame " + std::to_string(n.state.frame) + ")");
				continue;
			}
			// A mixed run's legacy node closes at its outro's end, not at the result: the others' stops are compared.
			if (!(mixed && n.legacy)) {
				firstStop = firstStop ? std::min(*firstStop, n.stoppedAt) : n.stoppedAt;
				lastStop = lastStop ? std::max(*lastStop, n.stoppedAt) : n.stoppedAt;
			}
			if (!n.lost.empty()) fail(who + " saw a disconnect (a member it still needed closed)");
			if (!n.closed) fail(who + " did not close its session");
			if (n.legacy) {
				// The older peer steps its whole outro on GGPO past E, held at no prediction limit, and ends by itself.
				if (mixed && n.state.frame != LegacyEndFrame(n))
					fail(who + " (the legacy node) ended at frame " + std::to_string(n.state.frame) + ", not its outro's end " +
					     std::to_string(LegacyEndFrame(n)));
				continue;
			}
			if (n.decidedFrame != static_cast<uint32_t>(g_options.resultAt)) fail(who + " decided the result at frame " + std::to_string(n.decidedFrame));
			if (n.stopFrame != static_cast<uint32_t>(stopFrame) || n.state.frame != stopFrame)
				fail(who + " stopped at frame " + std::to_string(n.stopFrame) + " (state " + std::to_string(n.state.frame) + "), not " + std::to_string(stopFrame));
			if (n.decidedDigest != atResult.digest) fail(who + " digest at the result's frame differs from the oracle");
			if (mixed) {
				// The legacy node says no bdone: a fighter closes once GGPO has lost it (after its own end), a spectator,
				// whose backend has no disconnect timeout, on the grace. Either within the grace.
				if (n.closed && n.closedAt - n.stoppedAt > std::chrono::milliseconds(net::BattleTeardown::kGraceMs + 3000))
					fail(who + " waited longer than the grace after its stop");
				continue;
			}
			if (n.closed && n.closeWhy != net::BattleTeardown::CloseWhy::AllDone) fail(who + " closed on the grace, not once every member had passed the result");
			if (n.goneAfterResult) fail(who + " lost a member after its stop: that one closed before this one could");
			if (n.closed && n.closedAt - n.stoppedAt > std::chrono::seconds(3) + std::chrono::milliseconds(stallMs))
				fail(who + " idled more than 3 s (plus the stall) after its stop");
			continue;
		}
		if (n.state.frame != g_options.frames) fail(who + " reached frame " + std::to_string(n.state.frame));
		else if (n.state.digest != oracle.digest) fail(who + " digest differs from the oracle");
		if (!n.spectator && played.synchronised && n.riftSamples == 0) fail(who + " had no rift sample to pace on");
		if (g_options.dropNode >= 0) {
			// A spectator dropped: only the host serves it, and it is told that a spectator went.
			const Node& gone = nodes[g_options.dropNode];
			bool told = false;
			for (const auto& l : n.lost) told = told || (l.seat == gone.seat && l.spectator && !l.fighter);
			if (n.layout.IsHost() && !told) fail(who + " (the host) was not told spectator seat " + std::to_string(gone.seat) + " was lost");
			for (const auto& l : n.lost)
				if (l.fighter) fail(who + " lost a fighter (seat " + std::to_string(l.seat) + ") when only a spectator dropped");
		} else if (!n.lost.empty()) {
			fail(who + " saw a disconnect");
		}
	}
	int policyDrops = 0;
	for (const Node& n : nodes) policyDrops += n.policyDrops;
	// Every row's spectators keep up (queues of a few frames against the policy's 32): none may be let go.
	if (policyDrops > 0) fail("the spectator policy let a spectator go that kept up");
	if (g_options.expectRollbacks && loads == 0) fail("impaired beyond the delay but no rollback ran");
	if (const int links = g_options.machines * (g_options.machines - 1); g_options.dropFirstInput && bridges.FirstInputsDropped() != links)
		fail("dropped " + std::to_string(bridges.FirstInputsDropped()) + " first inputs, not one on each of the " + std::to_string(links) + " fighter links");
	if (g_options.maxSkew >= 0 || g_options.minSkew >= 0) {
		if (played.maxSkew < 0) fail("the fighters' rift was never measured");
		else if (played.maxSkew < g_options.minSkew)
			fail("the fighters ran at most " + std::to_string(played.maxSkew) + " frames apart, under the " + std::to_string(g_options.minSkew) + " expected");
		else if (g_options.maxSkew >= 0 && played.maxSkew > g_options.maxSkew)
			fail("the fighters ran " + std::to_string(played.maxSkew) + " frames apart (at frame " + std::to_string(played.maxSkewFrame) + "), over " +
			     std::to_string(g_options.maxSkew));
	}
	// Nobody is left holding: the last member reaches the result soon after the first (GGPO's prediction window apart).
	if (firstStop && *lastStop - *firstStop > std::chrono::seconds(2) + std::chrono::milliseconds(stallMs))
		fail("the last stop came more than 2 s (plus the stall) after the first");
	return {{"passed", failures.empty()}, {"machines", g_options.machines}, {"spectators", g_options.spectators},
	        {"delay", g_options.delay}, {"frames", g_options.frames}, {"result_at", g_options.resultAt}, {"legacy_node", g_options.legacyNode}, {"stall_node", g_options.stallNode}, {"stall_ms", g_options.stallMs}, {"stall_silent", g_options.stallSilent}, {"high_bits", g_options.highBits}, {"ticks", played.ticks},
	        {"elapsed_ms", played.elapsedMs}, {"start_gate", g_options.startGate}, {"max_skew", played.maxSkew}, {"max_skew_frame", played.maxSkewFrame}, {"oracle", std::to_string(oracle.digest)}, {"datagrams", bridges.Offered()},
	        {"dropped", bridges.Dropped()}, {"first_inputs_dropped", bridges.FirstInputsDropped()}, {"failures", failures}, {"nodes", report}};
}

} // namespace

int main(int argc, char** argv) {
	g_options = ParseOptions(argc, argv);
	ggpo_set_assert_handler(OnGgpoAssert);
	WSADATA winsock{};
	CHECK(WSAStartup(MAKEWORD(2, 2), &winsock) == 0);
	timeBeginPeriod(1);
	bool passed = false;
	{
		const int count = g_options.machines + g_options.spectators;
		std::vector<Node> nodes(static_cast<size_t>(count));
		const Shape& shape = kShapes[g_options.machines - 2];
		const int base = FindPortBase(count);
		std::vector<int> used(shape.seats.begin(), shape.seats.begin() + g_options.machines);
		for (int i = 0; i < count; ++i) {
			Node& n = nodes[i];
			n.index = i;
			n.base = base + 100 * i; // the e2e layout: B = base + 100n
			n.spectator = i >= g_options.machines;
		n.legacy = g_options.resultAt >= 0 && (g_options.legacyEnd || i == g_options.legacyNode);
			if (!n.spectator) {
				n.seat = shape.seats[i];
				n.mask = shape.masks[i];
			} else {
				for (int seat = 0; n.seat < 0; ++seat)
					if (std::find(used.begin(), used.end(), seat) == used.end()) n.seat = seat;
				used.push_back(n.seat);
			}
		}
		PlanTheBattle(nodes);
		Bridges bridges(nodes);
		for (const Node& n : nodes) bridges.BindFor(n);
		OpenSessions(nodes);
		const Played played = Play(bridges, nodes);
		const nlohmann::json report = Judge(nodes, played, bridges);
		passed = report["passed"].get<bool>();
		std::puts(report.dump().c_str());
		for (const auto& why : report["failures"]) std::fprintf(stderr, "mesh: %s\n", why.get<std::string>().c_str());
		for (Node& n : nodes) {
			g_active = &n;
			n.session.Close();
		}
	}
	timeEndPeriod(1);
	WSACleanup();
	return passed ? 0 : 1;
}
