// The sidecar's instance environment (BUILD_PLAN I11) and online item rule (D15): the data folder, SFXT_ROOM, the
// port base, the native bridge's command line (I5), SFXT_BENCH_RANK, and EmberNet with no Ember xlive.dll loaded.
#include <windows.h>

#include <cstring>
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
	RenderingThreadCall();
	DataDirs();
	RoomSpecs();
	PortBases();
	BridgeCommandLines();
	BenchRanks();
	OnlineItems();
	Addresses();
	NoEmberXlive();
	std::puts("Sidecar instance passed");
	return 0;
}
