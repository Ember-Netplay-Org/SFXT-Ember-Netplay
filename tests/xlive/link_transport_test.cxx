// LinkTransport, the real I2 client (BUILD_PLAN §3 XT), on real loopback sockets.
//   SfxtXliveLinkTest          against mock_bridge.hxx: HELLO, SEAT, every frame both ways, REGISTER and its echo,
//                              reconnects, DENY, a malformed stream, and a stalled bridge that never blocks a caller
//   SfxtXliveLinkTest --hub    two transports through the real `sfxt-bridge hub` (SFXT_BRIDGE_EXE): the C++ ↔ Rust
//                              check of I2; exit 77 (skipped) when the variable is unset
#include "LinkTransport.hxx"
#include "Log.hxx"
#include "Members.hxx"
#include "mock_bridge.hxx"
#include "test_support.hxx"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using namespace xlive;
using xlive::mock::MockBridge;

namespace {

constexpr uint32_t kWaitMs = 5000;   // for anything that should take milliseconds; only a failure waits this long
constexpr int kSkipped = 77;         // ctest SKIP_RETURN_CODE

struct ReceivedDatagram {
	link::DatagramKind kind;
	uint8_t seat;
	uint16_t srcPort;
	uint16_t dstPort;
	std::vector<uint8_t> payload;
};

// Every event a transport delivered, in order, for the checks to read from the test's thread.
class Recorder : public ITransportListener {
public:
	void OnLinkUp() override { Note([&] { ++ups; events.push_back("up"); }); }
	void OnLinkDown() override { Note([&] { ++downs; events.push_back("down"); }); }
	void OnSeat(const link::Seat& f) override { Note([&] { seats.push_back(f); events.push_back("seat"); }); }
	void OnMember(const link::Member& f) override { Note([&] { members.push_back(f); }); }
	void OnDeny(link::DenyReason reason) override {
		Note([&] { events.push_back("deny " + std::to_string(static_cast<int>(reason))); });
	}
	void OnTcpIncoming(const link::TcpIncoming& f) override {
		Note([&] {
			incoming.push_back(f);
			events.push_back("incoming " + std::to_string(f.conn));
		});
	}
	void OnTcpAccepted(uint32_t conn) override { Note([&] { events.push_back("accepted " + std::to_string(conn)); }); }
	void OnTcpRefused(uint32_t conn) override { Note([&] { events.push_back("refused " + std::to_string(conn)); }); }
	void OnTcpData(uint32_t conn, const uint8_t* bytes, size_t size) override {
		Note([&] { tcp[conn].insert(tcp[conn].end(), bytes, bytes + size); });
	}
	void OnTcpFin(uint32_t conn) override { Note([&] { events.push_back("fin " + std::to_string(conn)); }); }
	void OnTcpReset(uint32_t conn) override { Note([&] { events.push_back("reset " + std::to_string(conn)); }); }
	void OnSession(uint8_t hostSeat, const link::SessionRecord& record) override {
		Note([&] {
			sessions.push_back(record);
			events.push_back("session " + std::to_string(hostSeat));
		});
	}
	void OnSessionDel(uint8_t hostSeat, const XNKID& xnkid) override {
		Note([&] { events.push_back("sessiondel " + std::to_string(hostSeat) + " " + std::to_string(xnkid.ab[0])); });
	}
	void OnLine(uint8_t srcSeat, const std::string& utf8) override {
		Note([&] { events.push_back("line " + std::to_string(srcSeat) + " " + utf8); });
	}
	void OnDatagram(link::DatagramKind kind, uint8_t srcSeat, uint16_t srcPort, uint16_t dstPort,
		const uint8_t* payload, size_t size) override {
		Note([&] { datagrams.push_back({kind, srcSeat, srcPort, dstPort, {payload, payload + size}}); });
	}

	// Waits until the predicate (run under the lock, reading the fields) holds.
	template <typename Predicate>
	bool Wait(Predicate predicate, uint32_t timeoutMs = kWaitMs) {
		std::unique_lock<std::mutex> hold(lock);
		return cv.wait_for(hold, std::chrono::milliseconds(timeoutMs), predicate);
	}
	bool HasEvent(const std::string& event) {
		return Wait([&] { return std::find(events.begin(), events.end(), event) != events.end(); });
	}
	template <typename Read>
	auto Get(Read read) {
		std::lock_guard<std::mutex> hold(lock);
		return read();
	}

	std::mutex lock;
	std::condition_variable cv;
	int ups = 0;
	int downs = 0;
	std::vector<std::string> events;
	std::vector<link::Seat> seats;
	std::vector<link::Member> members;
	std::vector<link::TcpIncoming> incoming;
	std::vector<link::SessionRecord> sessions;
	std::map<uint32_t, std::vector<uint8_t>> tcp;
	std::vector<ReceivedDatagram> datagrams;

private:
	template <typename Change>
	void Note(Change change) {
		{
			std::lock_guard<std::mutex> hold(lock);
			change();
		}
		cv.notify_all();
	}
};

link::Hello SampleHello(uint8_t requestedSeat = link::kAnySeat, const char* name = "Katie") {
	link::Hello hello;
	hello.pid = 0x4242;
	hello.requestedSeat = requestedSeat;
	hello.portBase = 17100;
	hello.xuid = 0x0009E2E000000001ull;
	hello.name = name;
	return hello;
}

link::RoomNonce SampleNonce() { return {1, 2, 3, 4, 5, 6, 7, 8}; }

link::Seat SampleSeat(uint8_t seat, uint8_t gen) {
	link::Seat f;
	f.seat = seat;
	f.gen = gen;
	f.ina = MemberInAddr(seat, gen);
	f.xnaddr = MemberXnAddr(seat, gen, SampleNonce());
	f.roomNonce = SampleNonce();
	return f;
}

link::Member SampleMember(uint8_t seat, uint8_t gen, const char* name) {
	link::Member f;
	f.seat = seat;
	f.gen = gen;
	f.up = true;
	f.ina = MemberInAddr(seat, gen);
	f.xnaddr = MemberXnAddr(seat, gen, SampleNonce());
	f.xuid = 0x0009E2E000000000ull | seat;
	f.rttMs = 12;
	f.name = name;
	return f;
}

LinkOptions OptionsFor(const MockBridge& bridge) {
	LinkOptions options;
	options.linkPort = bridge.port();
	return options;
}

std::vector<uint8_t> Pattern(size_t size, uint32_t seed) {
	std::vector<uint8_t> bytes(size);
	uint32_t x = seed;
	for (uint8_t& b : bytes) {
		x = x * 1664525u + 1013904223u;
		b = static_cast<uint8_t>(x >> 24);
	}
	return bytes;
}

// A transport connected to a mock, its HELLO read and a SEAT delivered (seat 2, gen 1).
struct Seated {
	explicit Seated(LinkOptions options = {}, bool echo = true) {
		bridge.SetRegisterEcho(echo);
		options.linkPort = bridge.port();
		transport = std::make_unique<LinkTransport>(options);
		transport->Start(SampleHello(), &recorder);
		CHECK(bridge.WaitFrames(0, 1, kWaitMs));
		CHECK(bridge.Send(0, link::Frame{SampleSeat(2, 1)}));
		CHECK(recorder.Wait([&] { return !recorder.seats.empty(); }));
	}
	~Seated() { transport->Stop(); }

	MockBridge bridge;
	Recorder recorder;
	std::unique_ptr<LinkTransport> transport;
};

void TestDefaults() {
	LinkOptions options;
	CHECK_EQ(options.linkPort, kDefaultBridgePort);
	CHECK_EQ(options.retryMs, 500u);      // I2 client: a retry every 500 ms
	CHECK_EQ(options.registerMs, 1000u);  // I2: REGISTER every 1 s until the echo
}

void TestPortFromEnvironment() {
	SetEnvironmentVariableA("SFXT_LINK_PORT", nullptr);
	SetEnvironmentVariableA("SFXT_BRIDGE_PORT", nullptr);
	CHECK_EQ(LinkPortFromEnvironment(), kDefaultBridgePort);
	SetEnvironmentVariableA("SFXT_BRIDGE_PORT", "17100");
	CHECK_EQ(LinkPortFromEnvironment(), 17100);   // L defaults to B
	SetEnvironmentVariableA("SFXT_LINK_PORT", "16900");
	CHECK_EQ(LinkPortFromEnvironment(), 16900);   // the e2e hub (I4)
	SetEnvironmentVariableA("SFXT_LINK_PORT", "70000");
	CHECK_EQ(LinkPortFromEnvironment(), 17100);   // not a port: as if unset
	SetEnvironmentVariableA("SFXT_LINK_PORT", "169x");
	CHECK_EQ(LinkPortFromEnvironment(), 17100);
	SetEnvironmentVariableA("SFXT_BRIDGE_PORT", "0");
	CHECK_EQ(LinkPortFromEnvironment(), kDefaultBridgePort);
	// B outside the sidecar's I4 window (1024..65520) is unusable for L and B alike, as the sidecar treats it.
	SetEnvironmentVariableA("SFXT_BRIDGE_PORT", "500");
	CHECK_EQ(LinkPortFromEnvironment(), kDefaultBridgePort);
	CHECK_EQ(PortBaseFromEnvironment(), kDefaultBridgePort);
	SetEnvironmentVariableA("SFXT_BRIDGE_PORT", "65521");
	CHECK_EQ(PortBaseFromEnvironment(), kDefaultBridgePort);
	SetEnvironmentVariableA("SFXT_BRIDGE_PORT", "65520");
	CHECK_EQ(PortBaseFromEnvironment(), 65520);
	SetEnvironmentVariableA("SFXT_BRIDGE_PORT", "1024");
	CHECK_EQ(PortBaseFromEnvironment(), 1024);
	CHECK_EQ(LinkPortFromEnvironment(), 1024);
	// SFXT_LINK_PORT keeps the plain 1..65535 rule: L is one port, not a base of 16.
	SetEnvironmentVariableA("SFXT_LINK_PORT", "500");
	CHECK_EQ(LinkPortFromEnvironment(), 500);
	SetEnvironmentVariableA("SFXT_BRIDGE_PORT", nullptr);
	CHECK_EQ(PortBaseFromEnvironment(), kDefaultBridgePort);
	SetEnvironmentVariableA("SFXT_LINK_PORT", nullptr);
	SetEnvironmentVariableA("SFXT_BRIDGE_PORT", nullptr);
}

// HELLO is the first frame, with every field as given; OnLinkUp comes with it; SEAT and MEMBER reach the listener.
void TestHelloAndSeat() {
	MockBridge bridge;
	Recorder recorder;
	LinkTransport transport(OptionsFor(bridge));
	CHECK(!transport.linkUp());
	transport.Start(SampleHello(3, "Katie"), &recorder);
	CHECK(bridge.WaitFrames(0, 1, kWaitMs));
	auto frames = bridge.Frames(0);
	const auto* hello = std::get_if<link::Hello>(&frames[0]);
	CHECK(hello);
	CHECK_EQ(hello->version, link::kVersion);
	CHECK_EQ(hello->pid, 0x4242u);
	CHECK_EQ(hello->requestedSeat, 3);
	CHECK_EQ(hello->portBase, 17100);
	CHECK_EQ(hello->xuid, 0x0009E2E000000001ull);
	CHECK_EQ(hello->name, std::string("Katie"));
	CHECK(recorder.Wait([&] { return recorder.ups == 1; }));
	CHECK(transport.linkUp());
	CHECK_EQ(transport.connects(), 1u);

	CHECK(bridge.Send(0, link::Frame{SampleSeat(3, 7)}));
	CHECK(bridge.Send(0, link::Frame{SampleMember(0, 1, "Host")}));
	CHECK(bridge.Send(0, link::Frame{SampleMember(3, 7, "Katie")}));
	CHECK(recorder.Wait([&] { return recorder.members.size() == 2; }));
	recorder.Get([&] {
		CHECK_EQ(recorder.seats.size(), 1u);
		const link::Seat& seat = recorder.seats[0];
		CHECK_EQ(seat.seat, 3);
		CHECK_EQ(seat.gen, 7);
		CHECK(std::memcmp(&seat.xnaddr, &SampleSeat(3, 7).xnaddr, sizeof seat.xnaddr) == 0);
		CHECK(seat.roomNonce == SampleNonce());
		CHECK_EQ(recorder.members[0].name, std::string("Host"));
		CHECK_EQ(recorder.members[0].rttMs, 12);
		CHECK_EQ(recorder.members[1].seat, 3);
		return 0;
	});
	transport.Stop();
	CHECK(!transport.linkUp());
}

// Every x→b call becomes its frame, in call order, TCP data split at 16 KiB; every b→x frame reaches its callback.
void TestFrameFlow() {
	Seated s;
	LinkTransport& t = *s.transport;
	std::vector<uint8_t> data = Pattern(40000, 1);   // three TCP_DATA frames: 16384, 16384, 7232
	link::SessionRecord record;
	record.xnkid.ab[0] = 0x85;
	record.maxPublic = 5;
	record.contexts = {{0x8000000A, 1}};

	t.TcpOpen({5, 1000, 0, 1000});
	t.TcpData(5, data.data(), data.size());
	t.TcpFin(5);
	t.TcpAccept(link::kBridgeConnBit | 9);
	t.TcpRefuse(link::kBridgeConnBit | 10);
	t.TcpReset(5);
	t.SessionPut(record);
	t.SessionDel(record.xnkid);
	t.SendLine(link::kAllOthers, "bslots 1 3");

	// HELLO + OPEN + 3 DATA + FIN + ACCEPTED + REFUSED + RESET + PUT + DEL + LINE
	CHECK(s.bridge.WaitFrames(0, 12, kWaitMs));
	auto frames = s.bridge.Frames(0);
	CHECK_EQ(frames.size(), 12u);
	std::vector<link::FrameType> types;
	for (const auto& f : frames) types.push_back(link::TypeOf(f));
	std::vector<link::FrameType> expected = {link::FrameType::Hello, link::FrameType::TcpOpen, link::FrameType::TcpData,
		link::FrameType::TcpData, link::FrameType::TcpData, link::FrameType::TcpFin, link::FrameType::TcpAccepted,
		link::FrameType::TcpRefused, link::FrameType::TcpReset, link::FrameType::SessionPut,
		link::FrameType::SessionDel, link::FrameType::Line};
	CHECK(types == expected);
	CHECK(s.bridge.TcpBytes(0, 5) == data);
	const auto* open = std::get_if<link::TcpOpen>(&frames[1]);
	CHECK(open && open->conn == 5 && open->srcPort == 1000 && open->dstSeat == 0 && open->dstPort == 1000);
	const auto* put = std::get_if<link::SessionPut>(&frames[9]);
	CHECK(put && put->record.maxPublic == 5 && put->record.contexts.size() == 1);
	const auto* line = std::get_if<link::Line>(&frames[11]);
	CHECK(line && line->seat == link::kAllOthers && line->text == "bslots 1 3");

	// b→x
	std::vector<uint8_t> back = Pattern(20000, 2);
	link::TcpIncoming incoming{link::kBridgeConnBit | 1, 1, 4, 1000, 1000};
	CHECK(s.bridge.Send(0, link::Frame{incoming}));
	CHECK(s.bridge.Send(0, link::Frame{link::TcpControl{link::TcpSignal::Accepted, 5}}));
	CHECK(s.bridge.Send(0, link::Frame{link::TcpControl{link::TcpSignal::Refused, 6}}));
	CHECK(s.bridge.Send(0, link::Frame{link::TcpData{5, {back.begin(), back.begin() + 16384}}}));
	CHECK(s.bridge.Send(0, link::Frame{link::TcpData{5, {back.begin() + 16384, back.end()}}}));
	CHECK(s.bridge.Send(0, link::Frame{link::TcpControl{link::TcpSignal::Fin, 5}}));
	CHECK(s.bridge.Send(0, link::Frame{link::TcpControl{link::TcpSignal::Reset, 7}}));
	CHECK(s.bridge.Send(0, link::Frame{link::Session{1, record}}));
	CHECK(s.bridge.Send(0, link::Frame{link::SessionDel{1, record.xnkid}}));
	CHECK(s.bridge.Send(0, link::Frame{link::Line{4, "sum 0.1 600 deadbeef"}}));
	CHECK(s.recorder.HasEvent("line 4 sum 0.1 600 deadbeef"));
	s.recorder.Get([&] {
		std::vector<std::string> expectedEvents = {"up", "seat", "incoming " + std::to_string(incoming.conn),
			"accepted 5", "refused 6", "fin 5", "reset 7", "session 1", "sessiondel 1 133",
			"line 4 sum 0.1 600 deadbeef"};
		CHECK(s.recorder.events == expectedEvents);
		CHECK(s.recorder.tcp[5] == back);
		CHECK_EQ(s.recorder.incoming[0].srcSeat, 1);
		CHECK_EQ(s.recorder.incoming[0].srcGen, 4);
		CHECK_EQ(s.recorder.sessions[0].maxPublic, 5u);
		return 0;
	});
}

// After SEAT, REGISTER (kind 0, own seat) every registerMs until the bridge echoes one; then datagrams flow both
// ways with their header fields, and only from the bridge's port.
void TestDatagrams() {
	LinkOptions options;
	options.registerMs = 100;   // the rule, faster
	Seated s(options, false);
	LinkTransport& t = *s.transport;
	CHECK(s.bridge.WaitDatagrams(3, kWaitMs));   // no echo: it keeps asking
	for (const auto& d : s.bridge.Datagrams()) {
		CHECK(d.datagram.kind == link::DatagramKind::Register);
		CHECK_EQ(d.datagram.seat, 2);
		CHECK(d.datagram.payload.empty());
		CHECK_EQ(d.fromPort, t.udpPort());
	}
	CHECK(!t.registered());

	s.bridge.SetRegisterEcho(true);
	auto start = std::chrono::steady_clock::now();
	while (!t.registered() && std::chrono::steady_clock::now() - start < std::chrono::milliseconds(kWaitMs)) {
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	CHECK(t.registered());
	size_t registers = s.bridge.Datagrams().size();
	std::this_thread::sleep_for(std::chrono::milliseconds(350));
	CHECK_EQ(s.bridge.Datagrams().size(), registers);   // registered: no more REGISTER

	std::vector<uint8_t> payload = Pattern(122, 3);   // the biggest VDP seen in the trace
	t.SendDatagram(link::DatagramKind::Vdp, 1, 1000, 1000, payload.data(), payload.size());
	t.SendDatagram(link::DatagramKind::Udp, link::kAllOthers, 1001, 1001, payload.data(), 4);
	CHECK(s.bridge.WaitDatagrams(registers + 2, kWaitMs));
	auto out = s.bridge.Datagrams();
	const link::Datagram& vdp = out[registers].datagram;
	CHECK(vdp.kind == link::DatagramKind::Vdp && vdp.seat == 1 && vdp.srcPort == 1000 && vdp.dstPort == 1000);
	CHECK(vdp.payload == payload);
	const link::Datagram& udp = out[registers + 1].datagram;
	CHECK(udp.kind == link::DatagramKind::Udp && udp.seat == link::kAllOthers && udp.payload.size() == 4);

	// A datagram from any other loopback port is not the bridge's and is dropped.
	link::Datagram stray;
	stray.kind = link::DatagramKind::Vdp;
	stray.seat = 5;
	stray.payload = {0xEE};
	std::vector<uint8_t> strayBytes;
	link::EncodeDatagram(stray, strayBytes);
	SOCKET other = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
	sockaddr_in to = MockBridge::Loopback(t.udpPort());
	sendto(other, reinterpret_cast<const char*>(strayBytes.data()), static_cast<int>(strayBytes.size()), 0,
		reinterpret_cast<const sockaddr*>(&to), sizeof to);
	closesocket(other);

	link::Datagram in;
	in.kind = link::DatagramKind::Vdp;
	in.seat = 0;
	in.srcPort = 1002;
	in.dstPort = 1002;
	in.payload = payload;
	s.bridge.SendDatagram(t.udpPort(), in);
	CHECK(s.recorder.Wait([&] { return !s.recorder.datagrams.empty(); }));
	std::this_thread::sleep_for(std::chrono::milliseconds(50));   // room for the stray to arrive, were it delivered
	s.recorder.Get([&] {
		CHECK_EQ(s.recorder.datagrams.size(), 1u);
		const ReceivedDatagram& d = s.recorder.datagrams[0];
		CHECK(d.kind == link::DatagramKind::Vdp && d.seat == 0 && d.srcPort == 1002 && d.dstPort == 1002);
		CHECK(d.payload == payload);
		return 0;
	});
}

// The bridge exits and comes back on the same port: OnLinkDown, calls while down are dropped, then a new
// connection with HELLO first and a new SEAT (a new identity, the core's business). NAME: a name set while down is the
// new HELLO's.
void TestReconnect() {
	Seated s;
	LinkTransport& t = *s.transport;
	s.bridge.Down();
	CHECK(s.recorder.Wait([&] { return s.recorder.downs == 1; }));
	CHECK(!t.linkUp());
	CHECK(!t.registered());
	t.TcpOpen({1, 1000, 0, 1000});   // dropped: the link is down
	t.SendLine(link::kAllOthers, "lost");
	uint8_t byte = 1;
	t.SendDatagram(link::DatagramKind::Vdp, 0, 1000, 1000, &byte, 1);
	std::this_thread::sleep_for(std::chrono::milliseconds(700));   // a retry or two against nothing
	t.SetHelloName("Renamed");
	s.bridge.Up();

	CHECK(s.bridge.WaitClients(2, kWaitMs));
	CHECK(s.recorder.Wait([&] { return s.recorder.ups == 2; }));
	CHECK(s.bridge.WaitFrames(1, 1, kWaitMs));
	std::this_thread::sleep_for(std::chrono::milliseconds(50));
	auto frames = s.bridge.Frames(1);
	CHECK_EQ(frames.size(), 1u);   // HELLO only: nothing queued while down came through
	CHECK(std::holds_alternative<link::Hello>(frames[0]));
	CHECK_EQ(std::get<link::Hello>(frames[0]).name, std::string("Renamed"));
	CHECK(std::get<link::Hello>(s.bridge.Frames(0)[0]).name != "Renamed");
	CHECK_EQ(t.connects(), 2u);

	CHECK(s.bridge.Send(1, link::Frame{SampleSeat(2, 2)}));
	CHECK(s.recorder.Wait([&] { return s.recorder.seats.size() == 2; }));
	CHECK(s.bridge.WaitDatagrams(1, kWaitMs));
	auto start = std::chrono::steady_clock::now();
	while (!t.registered() && std::chrono::steady_clock::now() - start < std::chrono::milliseconds(kWaitMs)) {
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	CHECK(t.registered());
	t.SendLine(0, "back");
	CHECK(s.bridge.WaitFrames(1, 2, kWaitMs));
	s.recorder.Get([&] {
		std::vector<std::string> expected = {"up", "seat", "down", "up", "seat"};
		CHECK(s.recorder.events == expected);
		CHECK_EQ(s.recorder.seats[1].gen, 2);
		return 0;
	});
}

// DENY reaches the listener before the close that follows it; the transport keeps retrying (a seat may free up).
void TestDeny() {
	MockBridge bridge;
	Recorder recorder;
	LinkTransport transport(OptionsFor(bridge));
	transport.Start(SampleHello(), &recorder);
	CHECK(bridge.WaitFrames(0, 1, kWaitMs));
	CHECK(bridge.Send(0, link::Frame{link::Deny{link::DenyReason::Full}}));
	bridge.Close(0);
	CHECK(recorder.Wait([&] { return recorder.downs == 1; }));
	recorder.Get([&] {
		std::vector<std::string> expected = {"up", "deny 1", "down"};
		CHECK(recorder.events == expected);
		return 0;
	});
	CHECK(bridge.WaitClients(2, kWaitMs));
	transport.Stop();
}

// Bytes that do not decode end the link (logged), and the transport reconnects.
void TestMalformedStream() {
	MockBridge bridge;
	Recorder recorder;
	Log log;
	std::mutex logLock;
	std::vector<std::string> lines;
	log.SetSink([&](const std::string& line) {
		std::lock_guard<std::mutex> hold(logLock);
		lines.push_back(line);
	});
	LinkOptions options = OptionsFor(bridge);
	options.log = &log;
	LinkTransport transport(options);
	transport.Start(SampleHello(), &recorder);
	CHECK(bridge.WaitFrames(0, 1, kWaitMs));
	CHECK(bridge.SendRaw(0, {1, 0, 0, 0, 0x7F}));   // n = 1, an unknown type
	CHECK(recorder.Wait([&] { return recorder.downs == 1; }));
	CHECK(bridge.WaitClients(2, kWaitMs));
	CHECK(recorder.Wait([&] { return recorder.ups == 2; }));
	CHECK(bridge.WaitClosed(0, kWaitMs));
	transport.Stop();
	std::lock_guard<std::mutex> hold(logLock);
	CHECK_EQ(lines.size(), 1u);
	CHECK(lines[0].find("xlive: link error: a malformed frame, reconnecting") != std::string::npos);
}

// While the bridge reads nothing, no call blocks: 8 MiB of TCP plus lines and datagrams go out in calls that each
// take well under 1 ms, and everything arrives in order once the bridge reads again.
void TestStalledBridgeNeverBlocks() {
	MockBridge bridge;
	bridge.SetReceiveBuffer(8 * 1024);
	Recorder recorder;
	LinkTransport transport(OptionsFor(bridge));
	transport.Start(SampleHello(), &recorder);
	CHECK(bridge.WaitFrames(0, 1, kWaitMs));
	CHECK(bridge.Send(0, link::Frame{SampleSeat(1, 1)}));
	CHECK(recorder.Wait([&] { return !recorder.seats.empty(); }));
	bridge.Stall(true);

	constexpr size_t kChunk = 64 * 1024;
	constexpr size_t kTotal = 8u << 20;
	std::vector<uint8_t> data = Pattern(kTotal, 4);
	LARGE_INTEGER frequency;
	QueryPerformanceFrequency(&frequency);
	double slowestMs = 0;
	int calls = 0;
	int slow = 0;
	auto timed = [&](auto call) {
		LARGE_INTEGER a, b;
		QueryPerformanceCounter(&a);
		call();
		QueryPerformanceCounter(&b);
		double ms = 1000.0 * static_cast<double>(b.QuadPart - a.QuadPart) / static_cast<double>(frequency.QuadPart);
		slowestMs = (std::max)(slowestMs, ms);
		++calls;
		if (ms > 1.0) ++slow;
	};
	uint8_t vdp[64] = {};
	for (size_t at = 0; at < kTotal; at += kChunk) {
		timed([&] { transport.TcpData(3, data.data() + at, kChunk); });
		timed([&] { transport.SendLine(0, "sum 0.1 60 0"); });
		timed([&] { transport.SendDatagram(link::DatagramKind::Vdp, 0, 1000, 1000, vdp, sizeof vdp); });
	}
	std::printf("stalled bridge: %d calls, %d over 1 ms, slowest %.3f ms\n", calls, slow, slowestMs);
	// A call that waited on the bridge would wait for the whole stall. A few over 1 ms are the scheduler preempting
	// the test (ctest runs tests in parallel), not the transport.
	CHECK(slow <= calls / 100);
	CHECK(slowestMs < 50.0);
	CHECK(transport.linkUp());   // 8 MiB is well under the queue's limit

	bridge.Stall(false);
	CHECK(bridge.WaitTcpBytes(0, 3, kTotal, 30000));
	CHECK(bridge.TcpBytes(0, 3) == data);
	transport.Stop();
}

// A bridge that stops reading for good is dropped once the queue passes its limit, and the link starts over.
void TestWedgedBridgeIsDropped() {
	MockBridge bridge;
	bridge.SetReceiveBuffer(8 * 1024);
	Recorder recorder;
	LinkOptions options = OptionsFor(bridge);
	options.maxQueuedBytes = 1u << 20;
	LinkTransport transport(options);
	transport.Start(SampleHello(), &recorder);
	CHECK(bridge.WaitFrames(0, 1, kWaitMs));
	bridge.Stall(true);

	std::vector<uint8_t> chunk = Pattern(64 * 1024, 5);
	// Up to 256 MiB: the socket buffers take a few MiB at most, then the queue fills.
	for (int i = 0; i < 4096 && recorder.Get([&] { return recorder.downs; }) == 0; ++i) {
		transport.TcpData(3, chunk.data(), chunk.size());
		if (i % 64 == 63) std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	CHECK(recorder.Wait([&] { return recorder.downs == 1; }));
	bridge.Stall(false);
	CHECK(bridge.WaitClients(2, kWaitMs));
	CHECK(recorder.Wait([&] { return recorder.ups == 2; }));
	transport.Stop();
}

// Stop sends BYE and closes; no event comes after it returns; it returns at once when there was never a bridge.
void TestStop() {
	{
		MockBridge bridge;
		Recorder recorder;
		LinkTransport transport(OptionsFor(bridge));
		transport.Start(SampleHello(), &recorder);
		CHECK(bridge.WaitFrames(0, 1, kWaitMs));
		CHECK(recorder.Wait([&] { return recorder.ups == 1; }));
		transport.Stop();
		CHECK(bridge.WaitClosed(0, kWaitMs));
		auto frames = bridge.Frames(0);
		CHECK_EQ(frames.size(), 2u);
		CHECK(std::holds_alternative<link::Bye>(frames[1]));
		size_t events = recorder.Get([&] { return recorder.events.size(); });
		std::this_thread::sleep_for(std::chrono::milliseconds(50));
		CHECK_EQ(recorder.Get([&] { return recorder.events.size(); }), events);
		CHECK_EQ(recorder.Get([&] { return recorder.downs; }), 0);   // Stop is not a link failure
	}
	{
		MockBridge placeholder;   // a port that was free a moment ago, now with nothing on it
		uint16_t port = placeholder.port();
		placeholder.Down();
		Recorder recorder;
		LinkOptions options;
		options.linkPort = port;
		LinkTransport transport(options);
		transport.Start(SampleHello(), &recorder);
		std::this_thread::sleep_for(std::chrono::milliseconds(600));
		auto start = std::chrono::steady_clock::now();
		transport.Stop();
		CHECK(std::chrono::steady_clock::now() - start < std::chrono::milliseconds(200));
		CHECK_EQ(recorder.Get([&] { return recorder.ups; }), 0);
	}
}

// The FrameQueue: blocks never reallocate under a frame, bytes are counted, Take hands them out oldest first.
void TestFrameQueue() {
	FrameQueue queue;
	std::vector<uint8_t> out;
	CHECK(!queue.Take(out));
	std::vector<const uint8_t*> starts;
	for (int i = 0; i < 20; ++i) {
		std::vector<uint8_t>& tail = queue.Tail();
		const uint8_t* before = tail.data();
		size_t size = tail.size();
		tail.resize(size + link::kFrameHeader + link::kMaxFrame, static_cast<uint8_t>(i));
		CHECK(size == 0 || tail.data() == before);   // room was reserved: no copy of what was queued
		queue.Added(link::kFrameHeader + link::kMaxFrame);
		if (size == 0) starts.push_back(tail.data());
	}
	CHECK_EQ(queue.bytes(), 20 * (link::kFrameHeader + link::kMaxFrame));
	CHECK(starts.size() >= 5);
	uint8_t expect = 0;
	size_t taken = 0;
	while (queue.Take(out)) {
		CHECK_EQ(out.front(), expect);
		expect = out.back() + 1;
		taken += out.size();
	}
	CHECK_EQ(taken, 20 * (link::kFrameHeader + link::kMaxFrame));
	CHECK_EQ(queue.bytes(), 0u);
	queue.Tail().push_back(1);
	queue.Added(1);
	queue.Clear();
	CHECK_EQ(queue.bytes(), 0u);
	CHECK(!queue.Take(out));
}

// A free loopback port for the hub (bound and released; the hub binds it a moment later).
uint16_t FreePort() {
	SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	sockaddr_in at = MockBridge::Loopback(0);
	int size = sizeof at;
	bind(s, reinterpret_cast<const sockaddr*>(&at), sizeof at);
	getsockname(s, reinterpret_cast<sockaddr*>(&at), &size);
	closesocket(s);
	return ntohs(at.sin_port);
}

bool WaitRegistered(const LinkTransport& t) {
	auto start = std::chrono::steady_clock::now();
	while (!t.registered()) {
		if (std::chrono::steady_clock::now() - start > std::chrono::milliseconds(kWaitMs)) return false;
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	return true;
}

// Two LinkTransports through the real `sfxt-bridge hub`: seats, members, a TCP connection both ways, datagrams and a
// line. The C++ ↔ Rust check of I2.
int HubTest() {
	char exe[MAX_PATH];
	DWORD n = GetEnvironmentVariableA("SFXT_BRIDGE_EXE", exe, sizeof exe);
	if (n == 0 || n >= sizeof exe) {
		std::printf("SFXT_BRIDGE_EXE is unset: skipped\n");
		return kSkipped;
	}
	uint16_t port = FreePort();
	std::string command = "\"" + std::string(exe) + "\" hub --link " + std::to_string(port);
	STARTUPINFOA startup{sizeof startup};
	PROCESS_INFORMATION hub{};
	CHECK(CreateProcessA(nullptr, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr,
		&startup, &hub));

	LinkOptions options;
	options.linkPort = port;
	Recorder a, b;
	LinkTransport ta(options), tb(options);
	link::Hello helloA = SampleHello(0, "Alpha");
	helloA.portBase = 27000;
	link::Hello helloB = SampleHello(1, "Bravo");
	helloB.portBase = 27100;
	helloB.xuid = helloA.xuid + 1;
	ta.Start(helloA, &a);
	tb.Start(helloB, &b);

	CHECK(a.Wait([&] { return !a.seats.empty(); }));
	CHECK(b.Wait([&] { return !b.seats.empty(); }));
	uint8_t seatA = a.Get([&] { return a.seats[0].seat; });
	uint8_t seatB = b.Get([&] { return b.seats[0].seat; });
	CHECK_EQ(seatA, 0);   // HELLO.requestedSeat, honoured by the hub
	CHECK_EQ(seatB, 1);
	CHECK(a.Wait([&] {
		return std::any_of(a.members.begin(), a.members.end(), [&](const link::Member& m) {
			return m.seat == seatB && m.up && m.name == "Bravo";
		});
	}));
	CHECK(WaitRegistered(ta));
	CHECK(WaitRegistered(tb));

	// TCP: Alpha dials Bravo's :1000, Bravo accepts, data both ways, FIN.
	ta.TcpOpen({1, 1000, seatB, 1000});
	CHECK(b.Wait([&] { return !b.incoming.empty(); }));
	link::TcpIncoming in = b.Get([&] { return b.incoming[0]; });
	CHECK(in.conn & link::kBridgeConnBit);
	CHECK_EQ(in.srcSeat, seatA);
	CHECK_EQ(in.dstPort, 1000);
	tb.TcpAccept(in.conn);
	CHECK(a.HasEvent("accepted 1"));
	std::vector<uint8_t> request = Pattern(100000, 6);
	std::vector<uint8_t> reply = Pattern(281, 7);   // the JoinRequest's size
	ta.TcpData(1, request.data(), request.size());
	tb.TcpData(in.conn, reply.data(), reply.size());
	CHECK(b.Wait([&] { return b.tcp[in.conn].size() >= request.size(); }));
	CHECK(a.Wait([&] { return a.tcp[1].size() >= reply.size(); }));
	CHECK(b.Get([&] { return b.tcp[in.conn] == request; }));
	CHECK(a.Get([&] { return a.tcp[1] == reply; }));
	ta.TcpFin(1);
	CHECK(b.HasEvent("fin " + std::to_string(in.conn)));

	// Datagrams and a line.
	std::vector<uint8_t> payload = Pattern(64, 8);
	ta.SendDatagram(link::DatagramKind::Vdp, seatB, 1000, 1000, payload.data(), payload.size());
	tb.SendDatagram(link::DatagramKind::Udp, link::kAllOthers, 1001, 1001, payload.data(), 8);
	CHECK(b.Wait([&] { return !b.datagrams.empty(); }));
	CHECK(a.Wait([&] { return !a.datagrams.empty(); }));
	b.Get([&] {
		const ReceivedDatagram& d = b.datagrams[0];
		CHECK(d.kind == link::DatagramKind::Vdp && d.seat == seatA && d.srcPort == 1000 && d.payload == payload);
		return 0;
	});
	a.Get([&] {
		const ReceivedDatagram& d = a.datagrams[0];
		CHECK(d.kind == link::DatagramKind::Udp && d.seat == seatB && d.dstPort == 1001 && d.payload.size() == 8);
		return 0;
	});
	ta.SendLine(seatB, "bslots 1 1");
	CHECK(b.HasEvent("line " + std::to_string(seatA) + " bslots 1 1"));

	ta.Stop();
	tb.Stop();
	TerminateProcess(hub.hProcess, 0);
	WaitForSingleObject(hub.hProcess, 5000);
	CloseHandle(hub.hThread);
	CloseHandle(hub.hProcess);
	return 0;
}

} // namespace

int main(int argc, char** argv) {
	WSADATA wsa;
	WSAStartup(MAKEWORD(2, 2), &wsa);
	if (argc > 1 && std::string(argv[1]) == "--hub") return HubTest();

	TestDefaults();
	TestPortFromEnvironment();
	TestFrameQueue();
	TestHelloAndSeat();
	TestFrameFlow();
	TestDatagrams();
	TestReconnect();
	TestDeny();
	TestMalformedStream();
	TestStalledBridgeNeverBlocks();
	TestWedgedBridgeIsDropped();
	TestStop();
	std::printf("SfxtXliveLink: all passed\n");
	return 0;
}
