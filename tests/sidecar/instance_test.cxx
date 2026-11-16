// The sidecar's instance environment (BUILD_PLAN I11) and online item rule (D15): the data folder, SFXT_ROOM, the
// port base, the native bridge's command line (I5), SFXT_BENCH_RANK, and EmberNet with no Ember xlive.dll loaded.
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

#include "EmberNetClient.hxx"
#include "Instance.hxx"
#include "test_support.hxx"

using namespace sfxt;
using namespace sfxt::instance;

namespace {

void DataDirs() {
	CHECK(ResolveDataDir(L"D:\\e2e\\i1\\data", L"C:\\Users\\p\\AppData\\Roaming") == L"D:\\e2e\\i1\\data");
	CHECK(ResolveDataDir(L"D:\\e2e\\i1\\data\\", nullptr) == L"D:\\e2e\\i1\\data");
	CHECK(ResolveDataDir(L"D:/e2e/data//", nullptr) == L"D:/e2e/data");
	CHECK(ResolveDataDir(L"D:\\", nullptr) == L"D:\\"); // a drive root keeps its slash
	CHECK(ResolveDataDir(nullptr, L"C:\\Users\\p\\AppData\\Roaming") == L"C:\\Users\\p\\AppData\\Roaming\\sfxt");
	CHECK(ResolveDataDir(L"", L"C:\\AppData") == L"C:\\AppData\\sfxt"); // set but empty is unset
	CHECK(ResolveDataDir(nullptr, nullptr).empty());
}

void RoomSpecs() {
	CHECK(ParseRoomSpec(nullptr).kind == RoomKind::None);
	CHECK(ParseRoomSpec("").kind == RoomKind::None);
	CHECK(ParseRoomSpec("host").kind == RoomKind::Host);
	CHECK(ParseRoomSpec("hub").kind == RoomKind::Hub);
	const RoomSpec join = ParseRoomSpec("join:ABCD-EFGH-JKLM");
	CHECK(join.kind == RoomKind::Join);
	CHECK_EQ(join.ticket, std::string("ABCD-EFGH-JKLM"));
	CHECK_EQ(ParseRoomSpec("join:node123@192.168.0.5:4000,10.0.0.2:4000").ticket, std::string("node123@192.168.0.5:4000,10.0.0.2:4000"));
	for (const char* bad : {"join:", "join:a b", "join:a\"b", "Host", "client", "join"}) CHECK(ParseRoomSpec(bad).kind == RoomKind::Invalid);
}

void PortBases() {
	CHECK_EQ(ParsePortBase(nullptr), kDefaultPortBase);
	CHECK_EQ(ParsePortBase(""), kDefaultPortBase);
	CHECK_EQ(ParsePortBase("17100"), 17100);
	CHECK_EQ(ParsePortBase("65520"), 65520); // B+15 = 65535, the last one that fits
	for (const char* bad : {"65521", "1023", "-1", "17000x", "x", "99999999999"}) CHECK_EQ(ParsePortBase(bad), 0);
}

// The default-base probe (BETA, I4 note), with a fake bind predicate so it needs no OS-reserved ports.
void PortProbe() {
	// Explicit set pins the configured base even when the predicate says it is busy.
	CHECK_EQ(ProbeUsablePortBase(17000, true, [](int) { return false; }), 17000);
	CHECK_EQ(ProbeUsablePortBase(25000, true, [](int) { return false; }), 25000);
	// Default base busy at 17000 and 18000, first free at 19000: step 1000 upward.
	const auto busyBelow19000 = [](int base) { return base >= 19000; };
	CHECK_EQ(ProbeUsablePortBase(17000, false, busyBelow19000), 19000);
	// Default base free: returned unchanged, no stepping.
	CHECK_EQ(ProbeUsablePortBase(17000, false, [](int) { return true; }), 17000);
	// Nothing in the window binds: fall back to the configured base (the retry/report path handles it as before).
	CHECK_EQ(ProbeUsablePortBase(17000, false, [](int) { return false; }), 17000);
	// Window boundary: a candidate whose B+kPortsPerInstance-1 would exceed 65535 is never offered. From a base that
	// only the out-of-window 65521 would satisfy, the probe gives up (returns the configured base) rather than offer it.
	CHECK_EQ(ProbeUsablePortBase(65000, false, [](int base) { return base == 65521; }), 65000);
	// The highest in-window base (65520, B+15 = 65535) is still offered when it binds.
	CHECK_EQ(ProbeUsablePortBase(65520, false, [](int base) { return base == 65520; }), 65520);
}

// ResolveConfiguredBase: the one place the SFXT_BRIDGE_PORT rule lives (F-probe-4). Unset/empty/garbage -> default and
// explicitSet false; a usable value -> itself and explicitSet true.
void ConfiguredBase() {
	bool explicitSet = true;
	_putenv_s("SFXT_BRIDGE_PORT", "");   // getenv "" counts as unset
	CHECK_EQ(ResolveConfiguredBase(&explicitSet), kDefaultPortBase);
	CHECK(!explicitSet);
	_putenv_s("SFXT_BRIDGE_PORT", "25000");
	explicitSet = false;
	CHECK_EQ(ResolveConfiguredBase(&explicitSet), 25000);
	CHECK(explicitSet);
	_putenv_s("SFXT_BRIDGE_PORT", "nonsense");   // garbage parses to 0 -> default, not explicitly set
	explicitSet = true;
	CHECK_EQ(ResolveConfiguredBase(&explicitSet), kDefaultPortBase);
	CHECK(!explicitSet);
	_putenv_s("SFXT_BRIDGE_PORT", "");   // leave the environment as the other tests expect
	CHECK(ResolveConfiguredBase(nullptr) == kDefaultPortBase);   // null explicitSet is allowed
}

// BindableUdpPort and BindableInstance (F-probe-2): the GGPO/seat sentinels are UDP-only, and a reserved UDP port at
// B+9 or B+10 must fail the instance probe even when the link base B binds.
void UdpProbe() {
	// A free ephemeral UDP port binds.
	const int free = [] {
		const SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
		sockaddr_in a{};
		a.sin_family = AF_INET;
		a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		a.sin_port = 0;
		bind(s, reinterpret_cast<sockaddr*>(&a), sizeof a);
		int n = sizeof a;
		getsockname(s, reinterpret_cast<sockaddr*>(&a), &n);
		const int port = ntohs(a.sin_port);
		closesocket(s);
		return port;
	}();
	CHECK(BindableUdpPort(free));

	// A UDP socket already on the port makes BindableUdpPort fail.
	sockaddr_in a{};
	a.sin_family = AF_INET;
	a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	a.sin_port = htons(static_cast<uint16_t>(free));
	const SOCKET udp = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
	CHECK(bind(udp, reinterpret_cast<sockaddr*>(&a), sizeof a) == 0);
	CHECK(!BindableUdpPort(free));

	// A TCP listener on the port does NOT make BindableUdpPort fail (it is UDP-only): bind a fresh free port's TCP leg
	// and prove the UDP probe of that same port still succeeds.
	closesocket(udp);
	const int udpFree = [] {
		const SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
		sockaddr_in b{};
		b.sin_family = AF_INET;
		b.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		b.sin_port = 0;
		bind(s, reinterpret_cast<sockaddr*>(&b), sizeof b);
		int n = sizeof b;
		getsockname(s, reinterpret_cast<sockaddr*>(&b), &n);
		const int port = ntohs(b.sin_port);
		closesocket(s);
		return port;
	}();
	sockaddr_in t{};
	t.sin_family = AF_INET;
	t.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	t.sin_port = htons(static_cast<uint16_t>(udpFree));
	const SOCKET tcp = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	CHECK(bind(tcp, reinterpret_cast<sockaddr*>(&t), sizeof t) == 0);
	CHECK(listen(tcp, 1) == 0);
	CHECK(BindableUdpPort(udpFree));   // a TCP user on the sentinel does not reject the UDP sentinel
	closesocket(tcp);

	// BindableInstance: a reserved GGPO-local sentinel (base+9) fails the instance probe though base itself is free.
	// Pick a base whose link legs and base+10 are free but hold base+9 with a UDP socket.
	const int base = [] {
		const SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
		sockaddr_in b{};
		b.sin_family = AF_INET;
		b.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		b.sin_port = 0;
		bind(s, reinterpret_cast<sockaddr*>(&b), sizeof b);
		int n = sizeof b;
		getsockname(s, reinterpret_cast<sockaddr*>(&b), &n);
		const int port = ntohs(b.sin_port);
		closesocket(s);
		return port - kGgpoLocalOffset;   // so base+9 == the (now free) ephemeral port
	}();
	if (base >= 1024 && base + kPortsPerInstance - 1 <= 65535) {
		sockaddr_in g{};
		g.sin_family = AF_INET;
		g.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		g.sin_port = htons(static_cast<uint16_t>(base + kGgpoLocalOffset));
		const SOCKET hold = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
		if (bind(hold, reinterpret_cast<sockaddr*>(&g), sizeof g) == 0) {
			CHECK(!BindableInstance(base));   // base+9 is taken: the whole instance is unusable
			CHECK(BindableUdpPort(base + kGgpoRemoteOffset));   // but base+10 was free
		}
		closesocket(hold);
	}
}

// The real BindableBase, against actually-bound loopback ports, to prove it tests the same socket types the bridge binds.
void BindProbe() {
	// A free ephemeral port binds both legs.
	const int free = [] {
		const SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
		sockaddr_in a{};
		a.sin_family = AF_INET;
		a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		a.sin_port = 0;
		bind(s, reinterpret_cast<sockaddr*>(&a), sizeof a);
		int n = sizeof a;
		getsockname(s, reinterpret_cast<sockaddr*>(&a), &n);
		const int port = ntohs(a.sin_port);
		closesocket(s);
		return port;
	}();
	CHECK(BindableBase(free));

	sockaddr_in a{};
	a.sin_family = AF_INET;
	a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	a.sin_port = htons(static_cast<uint16_t>(free));

	// TCP leg: a listener already on the port makes the probe fail (no SO_REUSEADDR, as the bridge binds).
	const SOCKET tcp = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	CHECK(bind(tcp, reinterpret_cast<sockaddr*>(&a), sizeof a) == 0);
	CHECK(listen(tcp, 1) == 0);
	CHECK(!BindableBase(free));
	closesocket(tcp);

	// UDP leg: the TCP listen now succeeds but a socket already on the UDP port makes the probe fail.
	const SOCKET udp = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
	CHECK(bind(udp, reinterpret_cast<sockaddr*>(&a), sizeof a) == 0);
	CHECK(!BindableBase(free));
	closesocket(udp);
}

void BridgeCommandLines() {
	CHECK_EQ(NativeBridgeArgs(true, "", 17000, {}), std::string("host --base 17000"));
	CHECK_EQ(NativeBridgeArgs(false, "ABCD-EFGH", 17100, {}), std::string("join \"ABCD-EFGH\" --base 17100"));
	BridgeExtras extras;
	extras.args = "--local";
	extras.impair = "*:class=ggpo,delay=40,jitter=10;1:loss=2";
	extras.impairSeed = "7";
	CHECK_EQ(NativeBridgeArgs(true, "", 17200, extras),
	         std::string("host --base 17200 --local --impair \"*:class=ggpo,delay=40,jitter=10;1:loss=2\" --seed 7"));
	extras = {};
	extras.args = "";
	extras.impairSeed = "";
	CHECK_EQ(NativeBridgeArgs(true, "", 17000, extras), std::string("host --base 17000")); // empty is unset
}

void BenchRanks() {
	CHECK_EQ(ParseBenchRank(nullptr), 0);
	CHECK_EQ(ParseBenchRank("1"), 1);
	CHECK_EQ(ParseBenchRank("5"), 5);
	for (const char* bad : {"0", "6", "A", "1x", ""}) CHECK_EQ(ParseBenchRank(bad), 0);
	// FLOW: a never benchmarked game (0) gets the default once; a player's own result stays; SFXT_BENCH_RANK wins.
	CHECK_EQ(RankToSeed(nullptr, 0, true), kDefaultRank);
	CHECK_EQ(kDefaultRank, kBestRank);
	for (uint32_t own = 1; own <= 5; ++own) CHECK_EQ(RankToSeed(nullptr, own, true), 0);
	CHECK_EQ(RankToSeed("3", 0, true), 3);
	CHECK_EQ(RankToSeed("3", 5, true), 3);
	CHECK_EQ(RankToSeed("9", 0, true), kDefaultRank);
	CHECK_EQ(RankToSeed("9", 4, true), 0);
	// Without Ember's native online (the game's own xlive, SFXT_NATIVE_ONLINE=0) the save keeps 0; SFXT_BENCH_RANK
	// is the player's explicit choice and still applies.
	CHECK_EQ(RankToSeed(nullptr, 0, false), 0);
	CHECK_EQ(RankToSeed("9", 0, false), 0);
	CHECK_EQ(RankToSeed("3", 0, false), 3);
	CHECK_EQ(RankToSeed(nullptr, 2, false), 0);
}

void OnlineItems() {
	CHECK(!NativeOnlineEnabled(nullptr, 0)); // the game folder's xlive: never native
	CHECK(NativeOnlineEnabled(nullptr, 1));  // Ember's: on by default
	CHECK(NativeOnlineEnabled("1", 1));
	CHECK(!NativeOnlineEnabled("0", 1));
	CHECK(!NativeOnlineEnabled("1", 0));
	CHECK(ChooseOnlineItem(nullptr, 1, true) == OnlineItem::Native);
	CHECK(ChooseOnlineItem(nullptr, 1, false) == OnlineItem::RoomOverlay); // no seat yet: the room first (D10)
	CHECK(ChooseOnlineItem("0", 1, true) == OnlineItem::RoomOverlay);
	CHECK(ChooseOnlineItem(nullptr, 0, true) == OnlineItem::RoomOverlay);
}

void Addresses() {
	// I1: seat 2 of generation 3 is 00 00 03 03 in network order.
	const unsigned char bytes[4] = {0x00, 0x00, 0x03, 0x03};
	unsigned ina;
	memcpy(&ina, bytes, sizeof ina);
	CHECK_EQ(FormatIna(ina), std::string("0.0.3.3"));
}

// This test process has no xlive.dll: every EmberNet call answers "none" without crashing.
void NoEmberXlive() {
	CHECK(GetModuleHandleW(L"xlive.dll") == nullptr);
	EmberNetClient& net = EmberNetClient::Get();
	CHECK_EQ(net.Version(), 0);
	CHECK(!net.Present());
	EmberNetMember self{};
	CHECK(!net.Self(self));
	EmberNetMember members[6];
	CHECK_EQ(net.Members(members, 6), 0);
	CHECK(!net.SendLine(-1, "bslots 1 1"));
	int from = -1;
	std::string line;
	CHECK(!net.PollLine(from, line));
	CHECK_EQ(net.PortBase(), 0);
	CHECK_EQ(net.SessionStarts(), 0);
}

} // namespace

void RenderingThreadCall() {
	std::vector<uint8_t> code(64, 0xCC);
	const uint8_t site[] = {0xB9, 0x78, 0x56, 0x34, 0x12, 0x8D, 0x97, 0xD0, 0, 0, 0, 0xE8, 1, 2, 3, 4,
	                        0xB9, 9, 9, 9, 9, 0x8D, 0x97, 0xD0, 0, 0, 0, 0x89, 0x87, 0x20, 0x01, 0, 0};
	CHECK_EQ(FindRenderingThreadCall(code.data(), code.size(), nullptr), -1L);
	memcpy(&code[10], site, sizeof site);
	uint32_t text = 0;
	CHECK_EQ(FindRenderingThreadCall(code.data(), code.size(), &text), 21L);
	CHECK_EQ(text, 0x12345678u);
	CHECK(PatchRenderingThreadCall(&code[21]));
	const uint8_t patched[] = {0x31, 0xC0, 0x90, 0x90, 0x90};
	CHECK(!memcmp(&code[21], patched, sizeof patched));
	CHECK(!PatchRenderingThreadCall(&code[21])); // already patched: not a call any more
	CHECK_EQ(FindRenderingThreadCall(code.data(), code.size(), nullptr), -1L);
	std::vector<uint8_t> twice(100, 0xCC);
	memcpy(&twice[0], site, sizeof site);
	memcpy(&twice[50], site, sizeof site);
	CHECK_EQ(FindRenderingThreadCall(twice.data(), twice.size(), nullptr), -1L); // ambiguous: left alone
}

int main() {
	WSADATA wsa;
	CHECK_EQ(WSAStartup(MAKEWORD(2, 2), &wsa), 0); // the bind probe test (BindProbe) uses loopback sockets
	RenderingThreadCall();
	DataDirs();
	RoomSpecs();
	PortBases();
	PortProbe();
	ConfiguredBase();
	UdpProbe();
	BindProbe();
	BridgeCommandLines();
	BenchRanks();
	OnlineItems();
	Addresses();
	NoEmberXlive();
	WSACleanup();
	std::puts("Sidecar instance passed");
	return 0;
}
