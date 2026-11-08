// The GGPO mesh under impairment (TEST_PLAN §3.3, BUILD_PLAN GG1): 2 to 4 real GGPO peers and up to 2 spectators in one
// process, on synthetic state (the game is not touched), with every datagram passing through a proxy that applies the
// I7 impairment model (tests/ggpo/impair.hxx, the bridge's model). It generalises Ember's ggpo_delay_rollback_test to
// N machines as the sidecar will run them (D3): one GGPO player per machine, a 4-byte input of two 16-bit pads packed
// by PadPack.hxx, so a spectator's combined input is N x 4 <= 16 bytes, inside GGPO's 18-byte spectator frame.
//
//   SfxtGgpoMeshTest --players N(2..4) [--spectators S(0..2)] [--delay d0,d1,..|auto] [--slots m0,m1,..]
//                    [--default-link oneway,jitter,loss%] [--link i-j:oneway,jitter,loss%[,at_ms+len_ms]]...
//                    [--drop-every K] [--frames F=600] [--hold H=4] [--seed X=1] [--corrupt-restore]
//                    [--expect-held] [--json <file>]
//
// Exit 0 when the run passed (for --corrupt-restore: when the corruption was detected), 1 otherwise. One JSON line goes
// to stdout (and to --json): Ember's fields plus players, links[], spectators[] and the bounds the run was judged by.
//
// Topology: node i is player i (GGPO player_num i + 1) for i < N, then the spectators. Every ordered pair of nodes that
// talk (every pair of players; player 0, the GGPO host, and each spectator) has its own proxy socket proxy[a][b]. Node a
// sends to b at proxy[a][b]; the proxy applies link (a, b) and sends the datagram to b from proxy[b][a], the address b
// was given for a, because GGPO tells endpoints apart by their address. Links are directional, so asymmetric networks
// work. The impairment arms when every node has synchronised (I7), so the handshake is not what is measured.
//
// The pass rules are TEST_PLAN §4.3, generalised to N machines in two ways (equal for a 1v1 with equal delays):
// - A peer's rollback depth on q's input is the one-way time from q less q's own delay (q sent frame f's input at its
//   frame f - d_q), so the depth bound takes, per incoming link, ceil(oneway) + ceil(jitter) - d_q.
// - With more than 2 players GGPO confirms q's frame only when every other peer has reported having it (PollNPlayers:
//   the min over n x n connect statuses), so the confirmation lag is the slowest two-hop path q -> i -> p, not the
//   direct link. The held-frames rule uses that path in place of the one-way link, plus a frame when a hop loses
//   datagrams (lossBump, as the depth rule has it).
// - Held frames push the peers' frame counts apart (this test does not pace, as Ember's does not; the sidecar does), so
//   in a run that expects held frames the depth is bounded by GGPO's prediction window only.
#define NOMINMAX
#include <winsock2.h>
#include <windows.h>
#include <mmsystem.h>
#include <ggponet.h>

#include "impair.hxx"
#include "net/DelayChoice.hxx"
#include "net/PadPack.hxx"
#include "test_support.hxx"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace imp = sfxt::impair;
namespace net = sfxt::net;
using Clock = std::chrono::steady_clock;

namespace {

constexpr int kMaxPlayers = GGPO_MAX_PLAYERS;
constexpr int kMaxSpectators = 2;
constexpr int kMaxNodes = kMaxPlayers + kMaxSpectators;
static_assert(kMaxNodes <= imp::kMaxSeats, "every node is an I7 seat");
constexpr int kInputBytes = sizeof(uint32_t);
// GAMEINPUT_MAX_BYTES (9) x GAMEINPUT_MAX_PLAYERS (2): what GGPO forwards to a spectator per frame (TEST_PLAN §1.3).
constexpr int kSpectatorFrameBytes = 18;
static_assert(kMaxPlayers * kInputBytes <= kSpectatorFrameBytes, "D3: 4 machines x 4 B must fit a spectator frame");
constexpr int kPredictionFrames = GGPO_MAX_PREDICTION_FRAMES;
constexpr double kFrameMs = 1000.0 / 60.0;
// As the sidecar sets it: SFxT's 10 s timeout (D20).
constexpr int kDisconnectTimeoutMs = 10000;
// TEST_PLAN §4.3: held frames are judged after the first 120 frames, at most 0.5 % of the rest, when the confirmation
// path is within the prediction window less a 2-frame margin.
constexpr int kHeldGraceFrames = 120;
constexpr double kHeldShare = 0.005;
constexpr int kHeldMarginFrames = kPredictionFrames - 2;
constexpr int kMaxDelay = net::kMaxDelayOverride;
constexpr uint64_t kFnvOffset = 1469598103934665603ull;
constexpr uint64_t kFnvPrime = 1099511628211ull;

struct LinkArg {
	int from = 0, to = 0;
	std::string spec;   // oneway,jitter,loss%[,at_ms+len_ms]
};

struct Options {
	int players = 2;
	int spectators = 0;
	std::vector<int> delays;   // empty: 2 each (SFxT's Auto floor, D20)
	bool autoDelay = false;
	std::vector<uint32_t> slots;
	std::string defaultLink;
	std::vector<LinkArg> links;
	uint32_t dropEvery = 0;
	int frames = 600;
	int hold = 4;
	uint64_t seed = 1;
	bool corruptRestore = false;
	bool expectHeld = false;
	std::string json;
};

[[noreturn]] void Usage(const std::string& why) {
	std::fprintf(stderr,
		"SfxtGgpoMeshTest: %s\n"
		"usage: SfxtGgpoMeshTest --players N [--spectators S] [--delay d0,d1,..|auto] [--slots m0,m1,..]\n"
		"       [--default-link oneway,jitter,loss%%] [--link i-j:oneway,jitter,loss%%[,at+len]]... [--drop-every K]\n"
		"       [--frames F] [--hold H] [--seed X] [--corrupt-restore] [--expect-held] [--json <file>]\n",
		why.c_str());
	std::exit(2);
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

std::optional<long long> Number(std::string_view s, long long lo, long long hi) {
	if (s.empty() || s.size() > 18) return std::nullopt;
	int base = 10;
	if (s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
		base = 16;
		s.remove_prefix(2);
	}
	long long v = 0;
	for (char c : s) {
		int digit = c >= '0' && c <= '9' ? c - '0' : base == 16 && c >= 'a' && c <= 'f' ? c - 'a' + 10
			: base == 16 && c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
		if (digit < 0 || digit >= base) return std::nullopt;
		v = v * base + digit;
	}
	if (v < lo || v > hi) return std::nullopt;
	return v;
}

int IntArg(std::string_view flag, std::string_view value, long long lo, long long hi) {
	const std::optional<long long> v = Number(value, lo, hi);
	if (!v) Usage(std::string(flag) + ": '" + std::string(value) + "' is not a number in " + std::to_string(lo) + ".." +
		std::to_string(hi));
	return static_cast<int>(*v);
}

Options ParseOptions(int argc, char** argv) {
	Options o;
	for (int i = 1; i < argc; ++i) {
		const std::string_view flag = argv[i];
		const auto value = [&]() -> std::string_view {
			if (i + 1 >= argc) Usage(std::string(flag) + " needs a value");
			return argv[++i];
		};
		if (flag == "--players") o.players = IntArg(flag, value(), 2, kMaxPlayers);
		else if (flag == "--spectators") o.spectators = IntArg(flag, value(), 0, kMaxSpectators);
		else if (flag == "--delay") {
			const std::string_view v = value();
			if (v == "auto") o.autoDelay = true;
			else for (std::string_view d : SplitOn(v, ',')) o.delays.push_back(IntArg(flag, d, 0, kMaxDelay));
		} else if (flag == "--slots") {
			for (std::string_view m : SplitOn(value(), ',')) o.slots.push_back(IntArg(flag, m, 1, net::kAllSlotsMask));
		} else if (flag == "--default-link") o.defaultLink = value();
		else if (flag == "--link") {
			const std::string_view v = value();
			const size_t dash = v.find('-'), colon = v.find(':');
			if (dash == std::string_view::npos || colon == std::string_view::npos || dash > colon)
				Usage("--link: '" + std::string(v) + "' is not i-j:oneway,jitter,loss");
			LinkArg link;
			link.from = IntArg(flag, v.substr(0, dash), 0, kMaxNodes - 1);
			link.to = IntArg(flag, v.substr(dash + 1, colon - dash - 1), 0, kMaxNodes - 1);
			link.spec = v.substr(colon + 1);
			o.links.push_back(link);
		} else if (flag == "--drop-every") o.dropEvery = IntArg(flag, value(), 0, imp::kMaxDropEvery);
		else if (flag == "--frames") o.frames = IntArg(flag, value(), 1, 36000);
		else if (flag == "--hold") o.hold = IntArg(flag, value(), 1, 600);
		else if (flag == "--seed") o.seed = static_cast<uint64_t>(IntArg(flag, value(), 0, 0x7FFFFFFF));
		else if (flag == "--corrupt-restore") o.corruptRestore = true;
		else if (flag == "--expect-held") o.expectHeld = true;
		else if (flag == "--json") o.json = value();
		else Usage("unknown option '" + std::string(flag) + "'");
	}
	if (!o.delays.empty() && o.delays.size() != 1 && static_cast<int>(o.delays.size()) != o.players)
		Usage("--delay takes one value or one per player");
	if (!o.slots.empty() && static_cast<int>(o.slots.size()) != o.players) Usage("--slots takes one mask per player");
	for (const LinkArg& l : o.links) {
		const int nodes = o.players + o.spectators;
		if (l.from >= nodes || l.to >= nodes || l.from == l.to) Usage("--link " + std::to_string(l.from) + "-" +
			std::to_string(l.to) + ": not a link of this mesh");
	}
	return o;
}

// The slots each machine owns. The defaults use both halves of the input wherever the player count allows: 1v1 as two
// local pairs (2v2 between two machines), 3 machines with one pair, 4 machines one slot each.
std::vector<uint32_t> SlotMasks(const Options& o) {
	std::vector<uint32_t> masks = o.slots;
	if (masks.empty()) {
		switch (o.players) {
		case 2: masks = {0x3, 0xC}; break;
		case 3: masks = {0x3, 0x4, 0x8}; break;
		default: masks = {0x1, 0x2, 0x4, 0x8}; break;
		}
	}
	uint32_t seen = 0;
	for (uint32_t m : masks) {
		if (!net::PackableMask(m) || (seen & m)) Usage("--slots: each mask is 1 or 2 of slots 0..3, no slot twice");
		seen |= m;
	}
	return masks;
}

// One link's impairment as an I7 rule body ("delay=..,jitter=..,loss=..[,outage=..][,drop_every=..]").
std::string RuleBody(std::string_view spec, uint32_t dropEvery) {
	const std::vector<std::string_view> parts = SplitOn(spec, ',');
	if (parts.size() != 3 && parts.size() != 4) Usage("link '" + std::string(spec) + "' is not oneway,jitter,loss[,at+len]");
	std::string body = "delay=" + std::string(parts[0]) + ",jitter=" + std::string(parts[1]) + ",loss=" + std::string(parts[2]);
	if (parts.size() == 4) body += ",outage=" + std::string(parts[3]);
	if (dropEvery) body += ",drop_every=" + std::to_string(dropEvery);
	return body;
}

// The I7 config of the datagrams node `origin` sends: the default link for every destination, then each --link from
// this origin as a seat rule (a seat rule beats '*' in the model's rule choice).
std::string OriginConfig(const Options& o, int origin) {
	std::string cfg;
	if (!o.defaultLink.empty()) cfg = "*:" + RuleBody(o.defaultLink, o.dropEvery);
	else if (o.dropEvery) cfg = "*:drop_every=" + std::to_string(o.dropEvery);
	for (const LinkArg& l : o.links) {
		if (l.from != origin) continue;
		if (!cfg.empty()) cfg += ';';
		cfg += std::to_string(l.to) + ":" + RuleBody(l.spec, o.dropEvery);
	}
	return cfg;
}

int CeilFrames(double ms) { return static_cast<int>(std::ceil(ms / kFrameMs - 1e-9)); }

struct State {
	int frame = 0;
	uint64_t digest = kFnvOffset;
};

struct NetStats {
	int maxPingMs = 0, maxKbps = 0, maxLocalBehind = 0, maxRemoteBehind = 0;
};

struct Node {
	int index = 0;
	bool spectator = false;
	unsigned short port = 0;
	GGPOSession* session = nullptr;
	GGPOPlayerHandle local = GGPO_INVALID_HANDLE;
	std::vector<GGPOPlayerHandle> remotes;   // players only: the other players, for network stats
	State state;
	bool running = false;
	int loads = 0, replayed = 0, depth = 0, stalls = 0, lateStalls = 0, zeroLoads = 0;
	int disconnects = 0, interrupts = 0, disconnectFlags = 0;
	int confirmed = -1;
	NetStats net;
};

// What every callback needs. GGPO's callbacks carry no context, so the node being driven is `active`, set before every
// call into its session (as in Ember's test).
struct Run {
	Options options;
	std::vector<uint32_t> masks;
	std::vector<int> delays;
	int players = 0;
};
Run g_run;
Node* g_active = nullptr;

uint32_t SlotPad(int frame, int slot, int hold) {
	// All 16 pad bits used, held for `hold` frames so prediction is sometimes right and sometimes wrong.
	return static_cast<uint32_t>(imp::SplitMix64((static_cast<uint64_t>(frame / hold) << 3) | static_cast<uint64_t>(slot))) &
		net::kPadBits;
}

uint32_t MachineInput(int machine, int frame) {
	net::SlotPads pads{};
	for (int slot = 0; slot < net::kMaxSlots; ++slot) pads[slot] = SlotPad(frame, slot, g_run.options.hold);
	return net::PackMachineInput(g_run.masks[machine], pads);
}

// The state step: the frame and every slot's pad as the simulation would see them (UnpackSlotPads of the synchronised
// inputs, D3), so a packing bug shows as a digest mismatch.
void Mix(State& state, const uint32_t* inputs) {
	const net::SlotPads pads = net::UnpackSlotPads(g_run.masks.data(), inputs, static_cast<size_t>(g_run.players));
	state.digest = (state.digest ^ static_cast<uint32_t>(state.frame)) * kFnvPrime;
	for (uint32_t pad : pads) state.digest = (state.digest ^ pad) * kFnvPrime;
	++state.frame;
}

State Oracle(int frames) {
	State oracle;
	for (int frame = 0; frame < frames; ++frame) {
		uint32_t inputs[kMaxPlayers]{};
		for (int k = 0; k < g_run.players; ++k)
			inputs[k] = frame < g_run.delays[k] ? 0 : MachineInput(k, frame - g_run.delays[k]);
		Mix(oracle, inputs);
	}
	return oracle;
}

bool __cdecl OnBegin(const char*) { return true; }

bool __cdecl OnSave(unsigned char** buffer, int* length, int* checksum, int frame) {
	CHECK(g_active->state.frame == frame);
	*buffer = static_cast<unsigned char*>(std::malloc(sizeof(State)));
	CHECK(*buffer);
	std::memcpy(*buffer, &g_active->state, sizeof(State));
	*length = sizeof(State);
	*checksum = static_cast<int>(g_active->state.digest);
	return true;
}

bool __cdecl OnLoad(unsigned char* buffer, int length) {
	CHECK(length == sizeof(State));
	State saved;
	std::memcpy(&saved, buffer, sizeof(saved));
	++g_active->loads;
	if (!saved.frame) ++g_active->zeroLoads;
	g_active->depth = std::max(g_active->depth, g_active->state.frame - saved.frame);
	const uint64_t wrongDigest = g_active->state.digest;
	g_active->state = saved;
	// The negative control (as Ember's): a restore that keeps the pre-rollback digest must end on a wrong digest.
	if (g_run.options.corruptRestore) g_active->state.digest = wrongDigest;
	return true;
}

bool __cdecl OnLog(char*, unsigned char*, int) { return true; }
void __cdecl OnFree(void* buffer) { std::free(buffer); }

void AdvancePlayer(Node& node) {
	uint32_t inputs[kMaxPlayers]{};
	int disconnected = 0;
	CHECK(ggpo_synchronize_input(node.session, inputs, g_run.players * kInputBytes, &disconnected) == GGPO_OK);
	node.disconnectFlags |= disconnected;
	Mix(node.state, inputs);
	CHECK(ggpo_advance_frame(node.session) == GGPO_OK);
}

bool __cdecl OnAdvance(int) {
	++g_active->replayed;
	AdvancePlayer(*g_active);
	return true;
}

bool __cdecl OnEvent(GGPOEvent* event) {
	switch (event->code) {
	case GGPO_EVENTCODE_RUNNING: g_active->running = true; break;
	case GGPO_EVENTCODE_DISCONNECTED_FROM_PEER: ++g_active->disconnects; break;
	case GGPO_EVENTCODE_CONNECTION_INTERRUPTED: ++g_active->interrupts; break;
	default: break;
	}
	return true;
}

// A spectator plays every frame it has (it cannot predict); false when the next one has not arrived.
bool PlaySpectatorFrame(Node& node) {
	uint32_t inputs[kMaxPlayers]{};
	int disconnected = 0;
	const GGPOErrorCode code = ggpo_synchronize_input(node.session, inputs, g_run.players * kInputBytes, &disconnected);
	if (code == GGPO_ERRORCODE_PREDICTION_THRESHOLD || code == GGPO_ERRORCODE_NOT_SYNCHRONIZED) return false;
	CHECK(code == GGPO_OK);
	Mix(node.state, inputs);
	CHECK(ggpo_advance_frame(node.session) == GGPO_OK);
	return true;
}

SOCKET BoundSocket(unsigned short& port) {
	SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
	CHECK(s != INVALID_SOCKET);
	sockaddr_in address{};
	address.sin_family = AF_INET;
	address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	CHECK(bind(s, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0);
	int size = sizeof(address);
	CHECK(getsockname(s, reinterpret_cast<sockaddr*>(&address), &size) == 0);
	port = ntohs(address.sin_port);
	return s;
}

// The single-threaded impairing proxy, pumped between ticks (as Ember's), one socket per ordered pair that talks.
class Mesh {
public:
	struct LinkStats {
		uint64_t offered = 0, dropped = 0, delayMsSum = 0;
	};

	Mesh(const Options& o, int nodes) : nodes_(nodes) {
		for (auto& row : sockets_) row.fill(INVALID_SOCKET);
		for (int origin = 0; origin < nodes; ++origin) {
			std::string why;
			const std::string text = OriginConfig(o, origin);
			std::optional<imp::Config> config = imp::Parse(text, &why);
			if (!config) Usage("impairment of node " + std::to_string(origin) + " ('" + text + "'): " + why);
			impairers_.emplace_back(std::move(*config), o.seed, imp::Arming::Manual);
		}
		for (int a = 0; a < nodes; ++a)
			for (int b = 0; b < nodes; ++b) {
				if (!Talks(a, b)) continue;
				sockets_[a][b] = BoundSocket(ports_[a][b]);
				u_long nonblocking = 1;
				CHECK(ioctlsocket(sockets_[a][b], FIONBIO, &nonblocking) == 0);
			}
	}
	~Mesh() {
		for (auto& row : sockets_)
			for (SOCKET s : row)
				if (s != INVALID_SOCKET) closesocket(s);
	}
	Mesh(const Mesh&) = delete;
	Mesh& operator=(const Mesh&) = delete;

	// Players talk to each other; a spectator talks to player 0, the GGPO host that serves it.
	bool Talks(int a, int b) const {
		if (a == b) return false;
		const int players = g_run.players;
		if (a < players && b < players) return true;
		return (a == 0 && b >= players) || (b == 0 && a >= players);
	}
	// Where node a sends to reach node b.
	unsigned short Port(int a, int b) const { return ports_[a][b]; }
	void SetNodePort(int node, unsigned short port) { nodePorts_[node] = port; }
	bool IsProxyPort(unsigned short port) const {
		for (const auto& row : ports_)
			for (unsigned short p : row)
				if (p && p == port) return true;
		return false;
	}

	void Arm() {
		const uint64_t now = NowMs();
		for (int a = 0; a < nodes_; ++a)
			for (int b = 0; b < nodes_; ++b)
				if (Talks(a, b)) impairers_[a].Arm(a, b, now);
	}

	void Pump() {
		const uint64_t now = NowMs();
		for (int a = 0; a < nodes_; ++a)
			for (int b = 0; b < nodes_; ++b)
				if (Talks(a, b)) Receive(a, b, now);
		for (size_t i = 0; i < pending_.size();) {
			Packet& p = pending_[i];
			if (p.dueMs > now) {
				++i;
				continue;
			}
			sockaddr_in target{};
			target.sin_family = AF_INET;
			target.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
			target.sin_port = htons(nodePorts_[p.to]);
			const int size = static_cast<int>(p.bytes.size());
			CHECK(sendto(sockets_[p.to][p.from], p.bytes.data(), size, 0, reinterpret_cast<sockaddr*>(&target),
				sizeof(target)) == size);
			p = std::move(pending_.back());
			pending_.pop_back();
		}
	}

	const LinkStats& Stats(int a, int b) const { return stats_[a][b]; }
	const imp::Impairer& Impairer(int origin) const { return impairers_[origin]; }

private:
	struct Packet {
		uint64_t dueMs;
		int from, to;
		std::vector<char> bytes;
	};

	static uint64_t NowMs() {
		static const Clock::time_point start = Clock::now();
		return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count());
	}

	void Receive(int a, int b, uint64_t now) {
		for (;;) {
			char bytes[4096];
			sockaddr_in source{};
			int size = sizeof(source);
			const int length = recvfrom(sockets_[a][b], bytes, sizeof(bytes), 0, reinterpret_cast<sockaddr*>(&source), &size);
			if (length == SOCKET_ERROR) {
				// WSAECONNRESET: an ICMP port-unreachable from an earlier send to a session that has closed.
				const int error = WSAGetLastError();
				CHECK(error == WSAEWOULDBLOCK || error == WSAECONNRESET);
				if (error == WSAEWOULDBLOCK) return;
				continue;
			}
			// Only node a sends here: anything else is a wiring bug in this test.
			CHECK(ntohs(source.sin_port) == nodePorts_[a]);
			LinkStats& stats = stats_[a][b];
			++stats.offered;
			const imp::Decision d = impairers_[a].Datagram(a, b, imp::DatagramClass::Ggpo, now);
			if (d.drop) {
				++stats.dropped;
				continue;
			}
			stats.delayMsSum += d.dueMs - now;
			pending_.push_back({d.dueMs, a, b, std::vector<char>(bytes, bytes + length)});
		}
	}

	int nodes_;
	std::array<std::array<SOCKET, kMaxNodes>, kMaxNodes> sockets_{};
	std::array<std::array<unsigned short, kMaxNodes>, kMaxNodes> ports_{};
	std::array<unsigned short, kMaxNodes> nodePorts_{};
	std::array<std::array<LinkStats, kMaxNodes>, kMaxNodes> stats_{};
	std::vector<imp::Impairer> impairers_;
	std::vector<Packet> pending_;
};

// The rule that applies to the datagrams from a to b, or null for a clean link.
const imp::Rule* LinkRule(const Mesh& mesh, int a, int b) {
	return imp::Select(mesh.Impairer(a).config(), b, imp::ClassFilter::Ggpo);
}

bool Lossy(const imp::Rule* r) { return r && (r->lossMillionths || r->dropEvery || !r->outages.empty()); }

// The bounds of TEST_PLAN §4.3, per player (see the header comment for the N-machine reading).
struct Bounds {
	int depth = 0;        // max rollback depth allowed
	bool mustRoll = false;
	int heldPathFrames = 0;   // the slowest confirmation path, ceil(oneway) + ceil(jitter) - sender's delay
	bool expectHeld = false;  // held frames allowed
	bool outage = false;      // a link of this peer's paths goes silent
};

Bounds PlayerBounds(const Mesh& mesh, int p) {
	Bounds b;
	int excess = 0;
	bool lossBump = false;
	const int n = g_run.players;
	for (int q = 0; q < n; ++q) {
		if (q == p) continue;
		const imp::Rule* r = LinkRule(mesh, q, p);
		const int e = r ? CeilFrames(r->delayMs) + CeilFrames(r->jitterMs) - g_run.delays[q] : -g_run.delays[q];
		excess = std::max(excess, e);
		b.mustRoll = b.mustRoll || e > 0;
		lossBump = lossBump || Lossy(r);
		// GGPO confirms q's frame on p when p has it and every other peer i has reported having it (2 players: the
		// direct link only, Poll2Players).
		for (int i = 0; i < n; ++i) {
			if (i == p || (n == 2 && i != q)) continue;
			double ms = 0, jitter = 0;
			bool outage = false, lossy = false;
			const auto add = [&](int from, int to) {
				if (const imp::Rule* hop = LinkRule(mesh, from, to)) {
					ms += hop->delayMs;
					jitter += hop->jitterMs;
					outage = outage || !hop->outages.empty();
					lossy = lossy || Lossy(hop);
				}
			};
			if (i != q) add(q, i);
			add(i, p);
			// A lost datagram costs the next one's frame: GGPO resends every unacknowledged input in each packet.
			const int path = CeilFrames(ms) + CeilFrames(jitter) + (lossy ? 1 : 0) - g_run.delays[q];
			b.heldPathFrames = std::max(b.heldPathFrames, path);
			b.outage = b.outage || outage;
		}
	}
	b.depth = std::min(kPredictionFrames, excess + 2 + (lossBump ? 1 : 0));
	b.expectHeld = b.outage || b.heldPathFrames > kHeldMarginFrames;
	return b;
}

// Auto delay as the sidecar chooses it (PL's DelayChoice), from the worst round trip to another player, taking the
// mean of each direction's jitter as the ping would see it.
int AutoDelay(const Mesh& mesh, int p) {
	int worst = 0;
	for (int q = 0; q < g_run.players; ++q) {
		if (q == p) continue;
		double rtt = 0;
		for (const imp::Rule* r : {LinkRule(mesh, p, q), LinkRule(mesh, q, p)})
			if (r) rtt += r->delayMs + r->jitterMs / 2.0;
		worst = std::max(worst, static_cast<int>(rtt));
	}
	return net::AutoDelayForRttMs(worst);
}

void SampleNetStats(Node& node) {
	for (GGPOPlayerHandle h : node.remotes) {
		GGPONetworkStats s{};
		if (ggpo_get_network_stats(node.session, h, &s) != GGPO_OK) continue;
		node.net.maxPingMs = std::max(node.net.maxPingMs, s.network.ping);
		node.net.maxKbps = std::max(node.net.maxKbps, s.network.kbps_sent);
		node.net.maxLocalBehind = std::max(node.net.maxLocalBehind, s.timesync.local_frames_behind);
		node.net.maxRemoteBehind = std::max(node.net.maxRemoteBehind, s.timesync.remote_frames_behind);
	}
}

// Every node's session: players with the others as remotes at their proxy ports, then player 1's spectators, added
// before the session synchronises (GGPO takes them only then).
void StartSessions(const Mesh& mesh, std::vector<Node>& peers) {
	static GGPOSessionCallbacks callbacks{};
	callbacks.begin_game = OnBegin;
	callbacks.save_game_state = OnSave;
	callbacks.load_game_state = OnLoad;
	callbacks.log_game_state = OnLog;
	callbacks.free_buffer = OnFree;
	callbacks.advance_frame = OnAdvance;
	callbacks.on_event = OnEvent;
	char loopback[] = "127.0.0.1";
	const int players = g_run.players, nodes = static_cast<int>(peers.size());
	for (int i = 0; i < players; ++i) {
		Node& node = peers[i];
		g_active = &node;
		CHECK(ggpo_start_session(&node.session, &callbacks, "sfxt-mesh", players, kInputBytes, node.port) == GGPO_OK);
		CHECK(ggpo_set_disconnect_timeout(node.session, kDisconnectTimeoutMs) == GGPO_OK);
		for (int j = 0; j < players; ++j) {
			GGPOPlayer player{};
			player.size = sizeof(player);
			player.player_num = j + 1;
			if (j == i) {
				player.type = GGPO_PLAYERTYPE_LOCAL;
				CHECK(ggpo_add_player(node.session, &player, &node.local) == GGPO_OK);
				CHECK(ggpo_set_frame_delay(node.session, node.local, g_run.delays[i]) == GGPO_OK);
				continue;
			}
			player.type = GGPO_PLAYERTYPE_REMOTE;
			strcpy_s(player.u.remote.ip_address, loopback);
			player.u.remote.port = mesh.Port(i, j);
			GGPOPlayerHandle handle = GGPO_INVALID_HANDLE;
			CHECK(ggpo_add_player(node.session, &player, &handle) == GGPO_OK);
			node.remotes.push_back(handle);
		}
	}
	for (int s = players; s < nodes; ++s) {
		GGPOPlayer spectator{};
		spectator.size = sizeof(spectator);
		spectator.type = GGPO_PLAYERTYPE_SPECTATOR;
		spectator.player_num = s + 1;
		strcpy_s(spectator.u.remote.ip_address, loopback);
		spectator.u.remote.port = mesh.Port(0, s);
		GGPOPlayerHandle handle = GGPO_INVALID_HANDLE;
		g_active = &peers[0];
		CHECK(ggpo_add_player(peers[0].session, &spectator, &handle) == GGPO_OK);
		g_active = &peers[s];
		CHECK(ggpo_start_spectating(&peers[s].session, &callbacks, "sfxt-mesh", players, kInputBytes, peers[s].port,
			loopback, mesh.Port(s, 0)) == GGPO_OK);
	}
}

struct Played {
	bool synchronised = false;
	int ticks = 0, overruns = 0;
	long long elapsedMs = 0;
};

// Synchronises the mesh, arms the links, plays every node to the last frame at 60 Hz and lets the last frames confirm.
Played Play(Mesh& mesh, std::vector<Node>& peers) {
	const int players = g_run.players, nodes = static_cast<int>(peers.size()), frames = g_run.options.frames;
	int pollOffset = 0;
	const auto poll = [&]() {
		mesh.Pump();
		// Rotating order, so no node is always polled first.
		++pollOffset;
		for (int k = 0; k < nodes; ++k) {
			Node& node = peers[(k + pollOffset) % nodes];
			g_active = &node;
			CHECK(ggpo_idle(node.session, 0) == GGPO_OK);
		}
	};
	const auto all = [&](auto pred) { return std::all_of(peers.begin(), peers.end(), pred); };
	const auto running = [](const Node& n) { return n.running; };
	const auto finished = [&](const Node& n) { return n.state.frame >= frames; };

	Played played;
	auto deadline = Clock::now() + std::chrono::seconds(20);
	while (!all(running) && Clock::now() < deadline) {
		poll();
		Sleep(1);
	}
	played.synchronised = all(running);
	if (!played.synchronised) return played;
	mesh.Arm();

	const Clock::time_point started = Clock::now();
	Clock::time_point next = started;
	deadline = started + std::chrono::milliseconds(static_cast<long long>(frames * kFrameMs) + 30000);
	while (!all(finished) && Clock::now() < deadline) {
		mesh.Pump();
		if (Clock::now() < next) {
			Sleep(1);
			continue;
		}
		const int tick = ++played.ticks;
		poll();
		for (int k = 0; k < players; ++k) {
			Node& node = peers[(k + tick) % players];
			g_active = &node;
			if (finished(node)) continue;
			uint32_t input = MachineInput(node.index, node.state.frame);
			const GGPOErrorCode code = ggpo_add_local_input(node.session, node.local, &input, kInputBytes);
			if (code == GGPO_ERRORCODE_PREDICTION_THRESHOLD) {
				++node.stalls;
				if (node.state.frame >= kHeldGraceFrames) ++node.lateStalls;
				continue;
			}
			CHECK(code == GGPO_OK);
			AdvancePlayer(node);
		}
		for (int s = players; s < nodes; ++s) {
			g_active = &peers[s];
			while (!finished(peers[s]) && PlaySpectatorFrame(peers[s])) {}
		}
		if (tick % 60 == 0)
			for (int k = 0; k < players; ++k) SampleNetStats(peers[k]);
		poll();
		next += std::chrono::nanoseconds(16666667);
		if (next < Clock::now()) {
			++played.overruns;
			next = Clock::now();
		}
	}
	played.elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - started).count();

	deadline = Clock::now() + std::chrono::seconds(10);
	for (bool done = false; !done && Clock::now() < deadline;) {
		poll();
		done = true;
		for (int k = 0; k < players; ++k) {
			CHECK(ggpo_get_last_confirmed_frame(peers[k].session, &peers[k].confirmed) == GGPO_OK);
			done = done && peers[k].confirmed >= frames - 1;
		}
		if (!done) Sleep(1);
	}
	return played;
}

std::string U64(uint64_t v) { return std::to_string(v); }

nlohmann::json LinkReport(const Mesh& mesh, int nodes, uint64_t& received, uint64_t& dropped) {
	nlohmann::json links = nlohmann::json::array();
	for (int a = 0; a < nodes; ++a)
		for (int b = 0; b < nodes; ++b) {
			if (!mesh.Talks(a, b)) continue;
			const Mesh::LinkStats& s = mesh.Stats(a, b);
			received += s.offered;
			dropped += s.dropped;
			const uint64_t delivered = s.offered - s.dropped;
			imp::Config one;
			if (const imp::Rule* r = LinkRule(mesh, a, b)) one.rules.push_back(*r);
			links.push_back({{"from", a}, {"to", b}, {"rule", imp::Canonical(one)}, {"sent", s.offered},
				{"dropped", s.dropped},
				{"delayed_ms_mean", delivered ? static_cast<double>(s.delayMsSum) / delivered : 0.0}});
		}
	return links;
}

// TEST_PLAN §4.3 over the run (see the header comment), as the JSON report; report["passed"] is the verdict.
nlohmann::json Judge(const Mesh& mesh, const std::vector<Node>& peers, const Played& played) {
	const Options& o = g_run.options;
	const int players = g_run.players, frames = o.frames;
	const State oracle = Oracle(frames);
	std::vector<std::string> failures;
	const auto fail = [&](std::string why) { failures.push_back(std::move(why)); };
	if (!played.synchronised) fail("the mesh did not synchronise in 20 s");

	bool mustRoll = false, expectHeld = o.expectHeld, heldThroughout = false;
	std::vector<Bounds> bounds;
	for (int k = 0; k < players; ++k) {
		bounds.push_back(PlayerBounds(mesh, k));
		mustRoll = mustRoll || bounds[k].mustRoll;
		expectHeld = expectHeld || bounds[k].expectHeld;
		heldThroughout = heldThroughout || bounds[k].outage || bounds[k].heldPathFrames >= kPredictionFrames;
	}
	// Held frames knock the peers' frame counts apart (this test does not pace, as Ember's does not), and that rift adds
	// to every rollback, even on clean links: where a path outlasts GGPO's window (or goes silent), so that frames are
	// held throughout, only the window itself bounds the depth.
	if (heldThroughout)
		for (Bounds& b : bounds) b.depth = kPredictionFrames;
	const int heldBound = static_cast<int>(std::ceil(kHeldShare * std::max(0, frames - kHeldGraceFrames)));

	bool confirmedAll = played.synchronised, digestsMatch = played.synchronised;
	int totalLoads = 0;
	nlohmann::json peerJson = nlohmann::json::array(), spectatorJson = nlohmann::json::array(),
		boundDepth = nlohmann::json::array(), delays = nlohmann::json::array();
	for (const Node& node : peers) {
		const std::string who = (node.spectator ? "spectator " : "player ") + std::to_string(node.index);
		if (node.state.frame != frames) fail(who + " reached frame " + std::to_string(node.state.frame));
		if (node.disconnects || node.disconnectFlags) fail(who + " saw a disconnect");
		if (node.spectator) {
			if (node.state.digest != oracle.digest) fail(who + " digest differs from the oracle");
			spectatorJson.push_back({{"node", node.index}, {"frames", node.state.frame}, {"digest", U64(node.state.digest)},
				{"disconnects", node.disconnects}, {"interrupts", node.interrupts}});
			continue;
		}
		const Bounds& b = bounds[node.index];
		confirmedAll = confirmedAll && node.confirmed >= frames - 1;
		digestsMatch = digestsMatch && node.state.digest == oracle.digest;
		totalLoads += node.loads;
		if (node.depth > b.depth)
			fail(who + " rolled back " + std::to_string(node.depth) + " frames, bound " + std::to_string(b.depth));
		if (!expectHeld && node.lateStalls > heldBound)
			fail(who + " held " + std::to_string(node.lateStalls) + " frames after frame " +
				std::to_string(kHeldGraceFrames) + ", bound " + std::to_string(heldBound));
		boundDepth.push_back(b.depth);
		delays.push_back(g_run.delays[node.index]);
		peerJson.push_back({{"node", node.index}, {"slots", g_run.masks[node.index]}, {"delay", g_run.delays[node.index]},
			{"digest", U64(node.state.digest)}, {"confirmed", node.confirmed}, {"loads", node.loads},
			{"replay_frames", node.replayed}, {"max_depth", node.depth}, {"bound_depth", b.depth},
			{"stalls", node.stalls}, {"late_stalls", node.lateStalls}, {"frame_zero_loads", node.zeroLoads},
			{"disconnects", node.disconnects}, {"interrupts", node.interrupts}, {"held_path_frames", b.heldPathFrames},
			{"max_ping_ms", node.net.maxPingMs}, {"max_kbps", node.net.maxKbps},
			{"max_local_frames_behind", node.net.maxLocalBehind}, {"max_remote_frames_behind", node.net.maxRemoteBehind}});
	}
	if (!confirmedAll) fail("not every player confirmed frame " + std::to_string(frames - 1));
	// TEST_PLAN §4.3's completion bound: the run takes at most 1.5x (2.5x where held frames are expected) the nominal
	// unimpaired time of frames x 1/60 s. Deviation (BUILD_PLAN GG1 (4)): where a confirmation path outlasts GGPO's
	// window, a peer advances at most the window's frames per path, so the run takes path / window of the nominal time;
	// the bound is 1.5x that when it exceeds 2.5x.
	int maxPathFrames = 0;
	for (const Bounds& b : bounds) maxPathFrames = std::max(maxPathFrames, b.heldPathFrames);
	const double windowFactor = 1.5 * maxPathFrames / kPredictionFrames;
	const double elapsedFactor = expectHeld ? std::max(2.5, windowFactor) : 1.5;
	const long long boundElapsedMs = static_cast<long long>(std::ceil(frames * kFrameMs * elapsedFactor));
	if (played.elapsedMs > boundElapsedMs)
		fail("the run took " + std::to_string(played.elapsedMs) + " ms, bound " + std::to_string(boundElapsedMs));
	bool passed;
	if (o.corruptRestore) {
		// The control passes only when the corruption was seen for the right reason: everything confirmed, a restore
		// ran, and the players' digests then disagree with the oracle.
		passed = confirmedAll && totalLoads > 0 && !digestsMatch;
	} else {
		if (!digestsMatch) fail("a player's digest differs from the oracle");
		// A run whose links outlast the delay but never rolled back proves nothing.
		if (mustRoll && totalLoads == 0) fail("impaired beyond the delay but no rollback ran");
		passed = failures.empty();
	}

	uint64_t received = 0, dropped = 0;
	nlohmann::json links = LinkReport(mesh, static_cast<int>(peers.size()), received, dropped);
	return {{"passed", passed}, {"native_gameplay", false}, {"players", players}, {"delays", delays},
		{"frames", frames}, {"hold", o.hold}, {"seed", o.seed}, {"corrupt_restore", o.corruptRestore},
		{"expect_held", expectHeld}, {"ticks", played.ticks}, {"overruns", played.overruns},
		{"confirmed_all", confirmedAll}, {"digests_match", digestsMatch}, {"elapsed_ms", played.elapsedMs},
		{"bound_elapsed_ms", boundElapsedMs},
		{"received", received}, {"dropped", dropped}, {"oracle", U64(oracle.digest)}, {"bound_depth", boundDepth},
		{"bound_stalls", expectHeld ? -1 : heldBound}, {"failures", failures}, {"links", links},
		{"spectators", spectatorJson}, {"peers", peerJson}};
}

} // namespace

int main(int argc, char** argv) {
	g_run.options = ParseOptions(argc, argv);
	const Options& o = g_run.options;
	g_run.players = o.players;
	g_run.masks = SlotMasks(o);
	const int nodes = o.players + o.spectators;

	WSADATA winsock{};
	CHECK(WSAStartup(MAKEWORD(2, 2), &winsock) == 0);
	timeBeginPeriod(1);
	bool passed = false;
	{
		// The proxy sockets stay bound for the whole run; the nodes' ports are reserved after them (bound, then freed
		// for GGPO to bind), so no node can be handed a proxy's port.
		Mesh mesh(o, nodes);
		for (int i = 0; i < o.players; ++i)
			g_run.delays.push_back(o.autoDelay ? AutoDelay(mesh, i) : o.delays.empty() ? net::kAutoDelayMin
				: o.delays.size() == 1 ? o.delays[0] : o.delays[i]);
		std::vector<Node> peers(static_cast<size_t>(nodes));
		for (int i = 0; i < nodes; ++i) {
			Node& node = peers[i];
			node.index = i;
			node.spectator = i >= o.players;
			for (bool unique = false; !unique;) {
				closesocket(BoundSocket(node.port));
				unique = !mesh.IsProxyPort(node.port);
				for (int j = 0; j < i; ++j) unique = unique && peers[j].port != node.port;
			}
			mesh.SetNodePort(i, node.port);
		}

		StartSessions(mesh, peers);
		const Played played = Play(mesh, peers);
		const nlohmann::json report = Judge(mesh, peers, played);
		passed = report["passed"].get<bool>();
		const std::string line = report.dump();
		std::puts(line.c_str());
		if (!o.json.empty()) {
			std::ofstream out(o.json, std::ios::binary);
			out << line << '\n';
			CHECK(out.good());
		}
		for (const auto& why : report["failures"]) std::fprintf(stderr, "mesh: %s\n", why.get<std::string>().c_str());

		for (Node& node : peers) {
			g_active = &node;
			CHECK(ggpo_close_session(node.session) == GGPO_OK);
		}
	}
	timeEndPeriod(1);
	WSACleanup();
	return passed ? 0 : 1;
}