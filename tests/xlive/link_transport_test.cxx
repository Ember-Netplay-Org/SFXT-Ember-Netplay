// LinkTransport, the real I2 client (BUILD_PLAN §3 XT), on real loopback sockets.
//   SfxtXliveLinkTest          against mock_bridge.hxx: HELLO, SEAT, lines both ways, the game's old frames dropped,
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
	void OnLine(uint8_t srcSeat, const std::string& utf8) override {
		Note([&] { events.push_back("line " + std::to_string(srcSeat) + " " + utf8); });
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
	explicit Seated(LinkOptions options = {}) {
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
	CHECK_EQ(options.retryMs, 500u);   // I2 client: a retry every 500 ms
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

// Lines go out in call order; b→x, SEAT, MEMBER and LINE reach the listener, and the game's own TCP and session frames
// that an older bridge may still send are decoded and dropped (no listener has them any more).
void TestFrameFlow() {
	Seated s;
	LinkTransport& t = *s.transport;
	t.SendLine(link::kAllOthers, "bslots 1 3");
	t.SendLine(4, "bend 1");
	CHECK(s.bridge.WaitFrames(0, 3, kWaitMs));
	auto frames = s.bridge.Frames(0);
	CHECK_EQ(frames.size(), 3u);
	const auto* toAll = std::get_if<link::Line>(&frames[1]);
	CHECK(toAll && toAll->seat == link::kAllOthers && toAll->text == "bslots 1 3");
	const auto* toOne = std::get_if<link::Line>(&frames[2]);
	CHECK(toOne && toOne->seat == 4 && toOne->text == "bend 1");

	link::SessionRecord record;
	record.xnkid.ab[0] = 0x85;
	CHECK(s.bridge.Send(0, link::Frame{link::TcpIncoming{link::kBridgeConnBit | 1, 1, 4, 1000, 1000}}));
	CHECK(s.bridge.Send(0, link::Frame{link::TcpControl{link::TcpSignal::Accepted, 5}}));
	CHECK(s.bridge.Send(0, link::Frame{link::TcpData{5, Pattern(8000, 2)}}));
	CHECK(s.bridge.Send(0, link::Frame{link::Session{1, record}}));
	CHECK(s.bridge.Send(0, link::Frame{link::SessionDel{1, record.xnkid}}));
	CHECK(s.bridge.Send(0, link::Frame{SampleMember(4, 1, "Guest")}));
	CHECK(s.bridge.Send(0, link::Frame{link::Line{4, "sum 0.1 600 deadbeef"}}));
	CHECK(s.recorder.HasEvent("line 4 sum 0.1 600 deadbeef"));
	s.recorder.Get([&] {
		std::vector<std::string> expectedEvents = {"up", "seat", "line 4 sum 0.1 600 deadbeef"};
		CHECK(s.recorder.events == expectedEvents);
		CHECK_EQ(s.recorder.members.size(), 1u);
		return 0;
	});
	CHECK(t.linkUp());   // dropped frames are no protocol error
}

// The bridge exits and comes back on the same port: OnLinkDown, calls while down are dropped, then a new
// connection with HELLO first and a new SEAT (a new identity, the core's business).
void TestReconnect() {
	Seated s;
	LinkTransport& t = *s.transport;
	s.bridge.Down();
	CHECK(s.recorder.Wait([&] { return s.recorder.downs == 1; }));
	CHECK(!t.linkUp());
	t.SendLine(link::kAllOthers, "lost");   // dropped: the link is down
	std::this_thread::sleep_for(std::chrono::milliseconds(700));   // a retry or two against nothing
	s.bridge.Up();

	CHECK(s.bridge.WaitClients(2, kWaitMs));
	CHECK(s.recorder.Wait([&] { return s.recorder.ups == 2; }));
	CHECK(s.bridge.WaitFrames(1, 1, kWaitMs));
	std::this_thread::sleep_for(std::chrono::milliseconds(50));
	auto frames = s.bridge.Frames(1);
	CHECK_EQ(frames.size(), 1u);   // HELLO only: nothing queued while down came through
	CHECK(std::holds_alternative<link::Hello>(frames[0]));
	CHECK_EQ(t.connects(), 2u);

	CHECK(s.bridge.Send(1, link::Frame{SampleSeat(2, 2)}));
	CHECK(s.recorder.Wait([&] { return s.recorder.seats.size() == 2; }));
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

// While the bridge reads nothing, no call blocks: 8 MiB of lines go out in calls that each take well under 1 ms, and
// every one arrives in order once the bridge reads again.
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

	constexpr size_t kLineBytes = 8000;   // a long line; the sidecar's are tens of bytes
	constexpr size_t kLines = (8u << 20) / kLineBytes;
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
	const std::string body(kLineBytes - 8, 'x');
	for (size_t i = 0; i < kLines; ++i) {
		const std::string line = std::to_string(100000 + i) + " " + body;
		timed([&] { transport.SendLine(0, line); });
	}
	std::printf("stalled bridge: %d calls, %d over 1 ms, slowest %.3f ms\n", calls, slow, slowestMs);
	// A call that waited on the bridge would wait for the whole stall. A few over 1 ms are the scheduler preempting
	// the test (ctest runs tests in parallel), not the transport.
	CHECK(slow <= calls / 100);
	CHECK(slowestMs < 50.0);
	CHECK(transport.linkUp());   // 8 MiB is well under the queue's limit

	bridge.Stall(false);
	CHECK(bridge.WaitFrames(0, 1 + kLines, 30000));
	const auto frames = bridge.Frames(0);
	for (size_t i = 0; i < kLines; ++i) {
		const auto* line = std::get_if<link::Line>(&frames[1 + i]);
		CHECK(line && line->text.compare(0, 6, std::to_string(100000 + i)) == 0);
	}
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

	const std::string line(60000, 'w');
	// Up to 240 MiB: the socket buffers take a few MiB at most, then the queue fills.
	for (int i = 0; i < 4096 && recorder.Get([&] { return recorder.downs; }) == 0; ++i) {
		transport.SendLine(0, line);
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

// Two LinkTransports through the real `sfxt-bridge hub`: seats, members and lines both ways. The C++ ↔ Rust check of I2.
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
	ta.SendLine(seatB, "bslots 1 1");
	CHECK(b.HasEvent("line " + std::to_string(seatA) + " bslots 1 1"));
	tb.SendLine(link::kAllOthers, "bslots 1 2");
	CHECK(a.HasEvent("line " + std::to_string(seatB) + " bslots 1 2"));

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
	TestReconnect();
	TestDeny();
	TestMalformedStream();
	TestStalledBridgeNeverBlocks();
	TestWedgedBridgeIsDropped();
	TestStop();
	std::printf("SfxtXliveLink: all passed\n");
	return 0;
}
