// SfxtXliveTraceReplay (BUILD_PLAN §3 M1): the host's call order from the XLLN trace (TRACE_SPEC §2), kept as an
// I10 xlive.log in data/host-sequence.txt, replayed against the xlive core on the fake hub. Each `xlive:` line is one
// call the host's game makes, with its arguments and the answer the trace saw; the core must answer the same and log
// exactly that line, stamp included (the fake clock is moved to each line's ms first). `link`, `traffic` and `tcp streams` lines are
// only expected, since nothing calls them. `trace:` lines are what the trace shows but xlive.log does not: the
// guest's side of the room, and the host's socket reads and writes, which I10 only counts in `traffic`.
//
// A guest member plays the rest of the room and checks what the trace implies at each step: it finds the host's
// session with the game's own Search query, sees the advertisement the host has at every step, connects to the
// lobby listener with its JoinRequest, streams battle input on VDP and finally drops. BUILD_PLAN M1 also asks for RX1's
// guest order; RX1 is blocked and wrote no guest-sequence.txt (GUEST_TRACE), so the guest's side follows ONLINE_FLOW §8
// until that trace exists.
//
// Handles in the file are names: the value an `-> h` gives is bound to the handle the core returned, and every later
// line has it substituted. The names in host-sequence.txt are still the values the core returns today (0x1000,
// E3000001, ...), so that substitution is the identity and a renumbering is not yet exercised: sigil names, with only
// sigil words substituted, would make it so.
//
// SFXT_TRACE_PRINT=1 prints every line the host logs, for writing a new sequence.
#include "session_peer.hxx"
#include "Sockets.hxx"
#include "test_support.hxx"

#include <algorithm>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#ifndef SFXT_TRACE_DATA_DIR
#define SFXT_TRACE_DATA_DIR "tests/xlive/data"
#endif

using namespace xlive;
using xlive::fake::FakeHub;
using xlive::test::SameRecord;

namespace {

constexpr uint64_t kHostXuid = 0x00090000E2E00000ull;
constexpr uint64_t kGuestXuid = 0x00090000E2E00001ull;
constexpr DWORD kVersion = 444020209;    // property 0x10000001, the build string's atol (XliveTypes.hxx)
constexpr DWORD kQosBitsPerSec = 64000;  // Session_XLive vf18 (ONLINE_FLOW §8)
constexpr uint32_t kFrameMs = 16;        // TRACE_SPEC §3: one VDP packet per frame, gaps of 16/17 ms
constexpr size_t kInputPacketSize = 62;  // TRACE_SPEC §3: the typical 1v1 packet, three `03 00 11` records

// One xlive with both modules, as XD's DllMain makes the process's.
struct Member {
	Member(FakeHub& hub, uint64_t xuid, const char* name) : bridge(hub) {
		context.id.xuid = xuid;
		context.id.name = name;
		context.log.SetSink([this](const std::string& line) { lines.push_back(line); });
		CreateSessionModule(context);
		CreateSocketModule(context);
	}
	~Member() {
		context.Stop();
		DestroySocketModule(context.sockets);
		DestroySessionModule(context.sessions);
	}
	Member(const Member&) = delete;
	Member& operator=(const Member&) = delete;

	template <typename F>
	auto On(F f) {
		Context::Scope scope(context);
		return f();
	}
	MemberRecord Self() const { return *context.members.Self(); }
	int LastError() { return On([] { return api::XSocketWSAGetLastError(); }); }

	fake::FakeTransport bridge;
	Context context;
	std::vector<std::string> lines;
};

std::vector<uint8_t> Pattern(size_t size, uint8_t seed) {
	std::vector<uint8_t> bytes(size);
	for (size_t i = 0; i < size; ++i) bytes[i] = static_cast<uint8_t>(i * 31 + seed + (i >> 8));
	return bytes;
}

// A 1v1 battle packet as TRACE_SPEC §3 shows it: the game-data length, then frames n, n-2 and n+2 (the last with ack
// n+1) of `[slot][07][01][frame u32 BE][ack u32 BE or ffffffff][3 x u16 buttons]`.
std::vector<uint8_t> InputPacket(uint8_t slot, uint32_t frame) {
	std::vector<uint8_t> p = {0x3C, 0x00};
	auto record = [&](uint32_t f, uint32_t ack) {
		const uint8_t head[] = {0x03, 0x00, 0x11, slot, 0x07, 0x01};
		p.insert(p.end(), std::begin(head), std::end(head));
		for (uint32_t v : {f, ack}) {
			for (int shift = 24; shift >= 0; shift -= 8) p.push_back(static_cast<uint8_t>(v >> shift));
		}
		p.insert(p.end(), 6, 0);
	};
	record(frame, 0xFFFFFFFFu);
	record(frame - 2, 0xFFFFFFFFu);
	record(frame + 2, frame + 1);
	CHECK_EQ(p.size(), kInputPacketSize);
	return p;
}

std::string Quad(IN_ADDR ina) {
	char text[16];
	std::snprintf(text, sizeof text, "%u.%u.%u.%u", ina.S_un.S_un_b.s_b1, ina.S_un.S_un_b.s_b2, ina.S_un.S_un_b.s_b3,
		ina.S_un.S_un_b.s_b4);
	return text;
}

IN_ADDR ParseQuad(const std::string& text) {
	unsigned a = 0, b = 0, c = 0, d = 0;
	CHECK_EQ(std::sscanf(text.c_str(), "%u.%u.%u.%u", &a, &b, &c, &d), 4);
	IN_ADDR ina{};
	ina.S_un.S_un_b = {static_cast<UCHAR>(a), static_cast<UCHAR>(b), static_cast<UCHAR>(c), static_cast<UCHAR>(d)};
	return ina;
}

std::vector<std::string> Words(const std::string& text) {
	std::istringstream in(text);
	std::vector<std::string> words;
	for (std::string w; in >> w;) words.push_back(w);
	return words;
}

struct Step {
	int line = 0;          // in the file, for messages
	uint32_t ms = 0;
	bool expectedOnly = false;
	bool trace = false;    // a `trace:` line (no xlive line of its own)
	std::string text;      // after "xlive: " or "trace: "
	size_t expected = 0;   // xlive steps: the index of its line among the expected lines
};

class Replay {
public:
	Replay() {
		const char* print = std::getenv("SFXT_TRACE_PRINT");
		print_ = print && *print && *print != '0';
	}

	void Load(const std::string& path) {
		std::ifstream in(path);
		CHECK(in.good());
		int number = 0;
		for (std::string line; std::getline(in, line);) {
			++number;
			if (!line.empty() && line.back() == '\r') line.pop_back();
			if (line.empty() || line[0] == '#') continue;
			Step step;
			step.line = number;
			char kind[8] = {};
			int at = 0;
			CHECK(std::sscanf(line.c_str(), "[%u] %7[a-z]: %n", &step.ms, kind, &at) == 2 && at > 0);
			step.text = line.substr(static_cast<size_t>(at));
			if (std::string(kind) == "trace") {
				step.trace = true;
			} else {
				CHECK_EQ(std::string(kind), std::string("xlive"));
				const std::string name = Words(step.text).at(0);
				step.expectedOnly = name == "link" || name == "traffic" || name == "tcp";
				step.expected = expected_.size();
				expected_.push_back(line);
			}
			steps_.push_back(step);
		}
		CHECK(!steps_.empty());
	}

	void Run() {
		for (const Step& step : steps_) {
			step_ = &step;
			CHECK(step.ms >= hub_.now());
			hub_.Advance(step.ms - hub_.now());
			if (step.trace) {
				Trace(step.text);
			} else if (!step.expectedOnly) {
				host_.On([&] { Call(step.text); });
			}
			hub_.Pump();
			Compare();
			// A call logs its own line; a `link`, `traffic` or `tcp streams` line only has to come in order, from a later step.
			if (!step.trace && !step.expectedOnly && consumed_ <= step.expected) Fail("the host logged no line for this step");
			// A session op (and a QoS listen) sends the record; a context set in between waits for the next one.
			if (step.text.rfind("XSession", 0) == 0 || step.text.rfind("XNetQosListen", 0) == 0) CheckRoomSeesTheAdvert();
		}
		if (consumed_ != expected_.size()) Fail("the file expects more lines than the host logged");
	}

	size_t steps() const { return steps_.size(); }

private:
	[[noreturn]] void Fail(const std::string& why) {
		std::fprintf(stderr, "host-sequence.txt line %d: %s\n  step: %s\n", step_ ? step_->line : 0, why.c_str(),
			step_ ? step_->text.c_str() : "");
		std::exit(1);
	}

	// Every line the host logged since the last step, against the file's next expected lines in order.
	void Compare() {
		for (; seen_ < host_.lines.size(); ++seen_) {
			const std::string& actual = host_.lines[seen_];
			if (print_) std::printf("%s\n", actual.c_str());
			if (consumed_ == expected_.size()) Fail("the host logged a line the file does not expect: " + actual);
			const std::string want = Substitute(expected_[consumed_]);
			if (want != actual) Fail("expected\n    " + want + "\n  the host logged\n    " + actual);
			++consumed_;
		}
	}

	std::string Substitute(const std::string& line) const {
		std::vector<std::string> words = Words(line);
		std::string out;
		for (const std::string& w : words) {
			auto bound = text_.find(w);
			if (!out.empty()) out += ' ';
			out += bound == text_.end() ? w : bound->second;
		}
		return out;
	}

	// The handle names: `-> name` binds name to the handle the call returned, as the log prints it.
	void Bind(const std::string& name, HANDLE h) {
		char text[32];
		std::snprintf(text, sizeof text, "%p", h);
		text_[name] = text;
		values_[name] = reinterpret_cast<uintptr_t>(h);
	}
	void Bind(const std::string& name, SOCKET s) {
		char text[32];
		std::snprintf(text, sizeof text, "0x%x", static_cast<unsigned>(s));
		text_[name] = text;
		values_[name] = static_cast<uintptr_t>(s);
	}
	uintptr_t Value(const std::string& name) {
		auto it = values_.find(name);
		if (it == values_.end()) Fail("handle " + name + " was not returned by an earlier line");
		return it->second;
	}
	SOCKET Socket(const std::string& name) { return static_cast<SOCKET>(Value(name)); }

	static std::string Result(const std::string& text) {
		const size_t arrow = text.rfind(" -> ");
		CHECK(arrow != std::string::npos);
		return text.substr(arrow + 4);
	}
	static unsigned long long Number(const std::string& text) { return std::strtoull(text.c_str(), nullptr, 0); }

	void Expect(unsigned long long got, const std::string& text) {
		const unsigned long long want = Number(Result(text));
		if (got != want) Fail("returned " + std::to_string(got) + ", the trace says " + std::to_string(want));
	}

	// An overlapped session op completes before it returns (D11): 997 and a done overlapped.
	template <typename F>
	void Overlapped(const std::string& text, F op) {
		XOVERLAPPED ov{};
		Expect(op(&ov), text);
		CHECK_EQ(static_cast<DWORD>(ov.InternalLow), DWORD{ERROR_SUCCESS});
	}

	// One host call, made from its line's name and arguments.
	void Call(const std::string& text) {
		const std::vector<std::string> w = Words(text);
		const std::string& name = w.at(0);
		const char* args = text.c_str() + name.size();
		unsigned a = 0, b = 0, c = 0;
		int d = 0;
		unsigned long long x = 0;
		char token[64] = {};

		if (name == "XLiveInitializeEx") {
			// XD's DllMain brings the process's xlive up here; the core's part is the link (D24). The line itself is
			// DllMain's (src/xlive/dll/DllMain.cxx:120, covered by tests/xlive/dll_test.cxx), so the test prints it.
			host_.context.log.Printf("XLiveInitializeEx -> 0");
			host_.context.Start(host_.bridge);
			guest_.context.Start(guest_.bridge);
		} else if (name == "XNotifyCreateListener") {
			CHECK_EQ(std::sscanf(args, " 0x%llx -> %63s", &x, token), 2);
			HANDLE h = api::XNotifyCreateListener(x);
			CHECK(h != nullptr);
			Bind(token, h);
		} else if (name == "XNotifyGetNext") {
			CHECK_EQ(std::sscanf(args, " %63s id 0x%x param 0x%x", token, &a, &b), 3);
			DWORD id = 0;
			ULONG_PTR param = 0;
			Expect(api::XNotifyGetNext(reinterpret_cast<HANDLE>(Value(token)), 0, &id, &param), text);
			CHECK_EQ(id, DWORD{a});
			CHECK_EQ(static_cast<unsigned>(param), b);
		} else if (name == "XNetStartup") {
			CHECK_EQ(std::sscanf(args, " size %u dgram %u stream %u", &a, &b, &c), 3);
			XNetStartupParams params{};
			params.cfgSizeOfStruct = static_cast<BYTE>(a);
			params.cfgSockMaxDgramSockets = static_cast<BYTE>(b);
			params.cfgSockMaxStreamSockets = static_cast<BYTE>(c);
			Expect(static_cast<unsigned>(api::XNetStartup(&params)), text);
		} else if (name == "XWSAStartup") {
			CHECK_EQ(std::sscanf(args, " 0x%x", &a), 1);
			WSADATA data{};
			Expect(static_cast<unsigned>(api::XWSAStartup(static_cast<WORD>(a), &data)), text);
		} else if (name == "XOnlineStartup") {
			Expect(api::XOnlineStartup(), text);
		} else if (name == "XOnlineCleanup") {
			Expect(api::XOnlineCleanup(), text);
		} else if (name == "XWSACleanup") {
			Expect(static_cast<unsigned>(api::XWSACleanup()), text);
		} else if (name == "XNetCleanup") {
			Expect(static_cast<unsigned>(api::XNetCleanup()), text);
		} else if (name == "XUserGetSigninState") {
			CHECK_EQ(std::sscanf(args, " %u", &a), 1);
			Expect(api::XUserGetSigninState(a), text);
		} else if (name == "XUserGetSigninInfo") {
			CHECK_EQ(std::sscanf(args, " %u flags %u xuid 0x%llx", &a, &b, &x), 3);
			XUSER_SIGNIN_INFO info{};
			Expect(api::XUserGetSigninInfo(a, b, &info), text);
			CHECK_EQ(info.xuid, x);
		} else if (name == "XUserCheckPrivilege") {
			CHECK_EQ(std::sscanf(args, " %u %u %d", &a, &b, &d), 3);
			BOOL allowed = FALSE;
			Expect(api::XUserCheckPrivilege(a, b, &allowed), text);
			CHECK_EQ(allowed, BOOL{d});
		} else if (name == "XUserGetName") {
			CHECK_EQ(std::sscanf(args, " %u \"%63[^\"]\"", &a, token), 2);
			char user[16] = {};
			Expect(api::XUserGetName(a, user, sizeof user), text);
			CHECK_EQ(std::string(user), std::string(token));
		} else if (name == "XUserGetXUID") {
			CHECK_EQ(std::sscanf(args, " %u 0x%llx", &a, &x), 2);
			XUID xuid = 0;
			Expect(api::XUserGetXUID(a, &xuid), text);
			CHECK_EQ(xuid, x);
		} else if (name == "XUserSetContext") {
			CHECK_EQ(std::sscanf(args, " %u 0x%x %u", &a, &b, &c), 3);
			Expect(api::XUserSetContext(a, b, c), text);
		} else if (name == "XUserSetProperty") {
			unsigned size = 0;
			CHECK_EQ(std::sscanf(args, " %u 0x%x size %u value %u", &a, &b, &size, &c), 4);
			const ULONGLONG value = c;   // an int64 property's low half is the logged value
			CHECK(size == 4 || size == 8);
			Expect(api::XUserSetProperty(a, b, size, &value), text);
		} else if (name == "XSocketCreate") {
			CHECK_EQ(std::sscanf(args, " type %d protocol %u -> %63s", &d, &a, token), 3);
			SOCKET s = api::XSocketCreate(AF_INET, d, static_cast<int>(a));
			CHECK(s != INVALID_SOCKET);
			// What the game's socket policies do between Create and Bind, unlogged (GUEST_TRACE §3.2): every socket
			// non-blocking, TCP_NODELAY on the stream, SO_BROADCAST on the UDP one.
			ULONG on = 1;
			CHECK_EQ(api::XSocketIOCTLSocket(s, FIONBIO, &on), 0);
			const int one = 1;
			if (d == SOCK_STREAM) {
				CHECK_EQ(api::XSocketSetSockOpt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&one), 4), 0);
			} else if (a == IPPROTO_UDP) {
				CHECK_EQ(api::XSocketSetSockOpt(s, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&one), 4), 0);
			}
			Bind(token, s);
		} else if (name == "XSocketBind") {
			CHECK_EQ(std::sscanf(args, " %63s port %u", token, &a), 2);
			SOCKET s = Socket(token);
			if (a == kPortPing) {
				// The QoS receiver's :1002 is the one blocking socket (Socket::vf13(1)).
				ULONG off = 0;
				CHECK_EQ(api::XSocketIOCTLSocket(s, FIONBIO, &off), 0);
			}
			sockaddr_in any{};
			any.sin_family = AF_INET;
			any.sin_port = htons(static_cast<u_short>(a));
			Expect(static_cast<unsigned>(api::XSocketBind(s, reinterpret_cast<const sockaddr*>(&any), sizeof any)), text);
			if (a == kPortGame && Number(Result(text)) == 0 && !IsStream(s)) battle_ = s;   // the VDP battle stream
		} else if (name == "XSocketListen") {
			CHECK_EQ(std::sscanf(args, " %63s port %u backlog %d", token, &a, &d), 3);
			Expect(static_cast<unsigned>(api::XSocketListen(Socket(token), d)), text);
		} else if (name == "XSocketAccept") {
			char from[64] = {}, out[64] = {};
			CHECK_EQ(std::sscanf(args, " %63s %63s -> %63s", token, from, out), 3);
			sockaddr_in peer{};
			INT peerlen = sizeof peer;
			SOCKET s = api::XSocketAccept(Socket(token), reinterpret_cast<sockaddr*>(&peer), &peerlen);
			if (s == INVALID_SOCKET) Fail("no connection to accept (error " + std::to_string(api::XSocketWSAGetLastError()) + ")");
			const std::string endpoint = Quad(peer.sin_addr) + ":" + std::to_string(ntohs(peer.sin_port));
			if (endpoint != from) Fail("accepted " + endpoint + ", the trace says " + from);
			Bind(out, s);
		} else if (name == "XSocketClose") {
			CHECK_EQ(std::sscanf(args, " %63s", token), 1);
			Expect(static_cast<unsigned>(api::XSocketClose(Socket(token))), text);
		} else if (name == "XNetGetTitleXnAddr") {
			XNADDR xna{};
			Expect(api::XNetGetTitleXnAddr(&xna), text);
			CHECK(xna == host_.Self().xnaddr);
		} else if (name == "XNetInAddrToXnAddr") {
			CHECK_EQ(std::sscanf(args, " %63s", token), 1);
			XNADDR xna{};
			const IN_ADDR ina = ParseQuad(token);
			Expect(static_cast<unsigned>(api::XNetInAddrToXnAddr(ina, &xna, nullptr)), text);
			if (ina.s_addr == guest_.Self().ina.s_addr) CHECK(xna == guest_.Self().xnaddr);
		} else if (name == "XNetQosListen") {
			unsigned size = 0;
			CHECK_EQ(std::sscanf(args, " flags 0x%x size %u", &a, &size), 2);
			const std::vector<uint8_t> data = Pattern(size, 0x51);
			const DWORD bits = (a & kQosListenSetBitsPerSec) ? kQosBitsPerSec : 0;
			Expect(static_cast<unsigned>(api::XNetQosListen(&info_.sessionID, size ? data.data() : nullptr, size, bits, a)),
				text);
		} else if (name == "XSessionCreate") {
			CHECK_EQ(std::sscanf(args, " flags 0x%x public %u private %u host %d", &a, &b, &c, &d), 4);
			CHECK_EQ(d, 1);   // this is the host's sequence
			ULONGLONG nonce = 0;
			Overlapped(text, [&](PXOVERLAPPED ov) { return api::XSessionCreate(a, 0, b, c, &nonce, &info_, ov, &session_); });
			CHECK(IsEmberHandle(session_));
			CHECK(info_.hostAddress == host_.Self().xnaddr);
		} else if (name == "XSessionJoinLocal") {
			CHECK_EQ(std::sscanf(args, " %63s count %u", token, &a), 2);
			Bind(token, session_);   // the session handle is first printed here
			const DWORD user0 = 0;
			const BOOL isPrivate = TRUE;   // TRACE_SPEC §2.3: the host's own slot is private
			CHECK_EQ(a, 1u);
			Overlapped(text, [&](PXOVERLAPPED ov) { return api::XSessionJoinLocal(session_, 1, &user0, &isPrivate, ov); });
		} else if (name == "XSessionModify") {
			CHECK_EQ(std::sscanf(args, " flags 0x%x public %u private %u", &a, &b, &c), 3);
			Overlapped(text, [&](PXOVERLAPPED ov) { return api::XSessionModify(session_, a, b, c, ov); });
		} else if (name == "XSessionJoinRemote" || name == "XSessionLeaveRemote") {
			CHECK_EQ(std::sscanf(args, " count %u", &a), 1);
			CHECK_EQ(a, 1u);   // the one guest
			const XUID guest = kGuestXuid;
			const BOOL isPrivate = FALSE;
			Overlapped(text, [&](PXOVERLAPPED ov) {
				return name == "XSessionJoinRemote" ? api::XSessionJoinRemote(session_, 1, &guest, &isPrivate, ov)
													: api::XSessionLeaveRemote(session_, 1, &guest, ov);
			});
		} else if (name == "XSessionStart") {
			const uint32_t before = host_.context.sessions->SessionOf(session_)->startCount;
			Overlapped(text, [&](PXOVERLAPPED ov) { return api::XSessionStart(session_, 0, ov); });
			CHECK_EQ(host_.context.sessions->SessionOf(session_)->startCount, before + 1);
		} else if (name == "XSessionEnd") {
			Overlapped(text, [&](PXOVERLAPPED ov) { return api::XSessionEnd(session_, ov); });
		} else if (name == "XSessionWriteStats") {
			CHECK_EQ(std::sscanf(args, " xuid 0x%llx views %u", &x, &a), 2);
			CHECK_EQ(a, 0u);
			Overlapped(text, [&](PXOVERLAPPED ov) { return api::XSessionWriteStats(session_, x, 0, nullptr, ov); });
		} else if (name == "XSessionDelete") {
			Overlapped(text, [&](PXOVERLAPPED ov) { return api::XSessionDelete(session_, ov); });
			deleted_ = true;
			hub_.Pump();
			if (hub_.SessionCount() != 0) Fail("the hub still holds the deleted session");
		} else if (name == "XCloseHandle") {
			CHECK_EQ(std::sscanf(args, " %63s", token), 1);
			Expect(api::XCloseHandle(reinterpret_cast<HANDLE>(Value(token))) ? 1u : 0u, text);
		} else {
			Fail("no replay for " + name);
		}
	}

	bool IsStream(SOCKET s) {
		int type = 0;
		INT len = sizeof type;
		CHECK_EQ(api::XSocketGetSockOpt(s, SOL_SOCKET, SO_TYPE, reinterpret_cast<char*>(&type), &len), 0);
		return type == SOCK_STREAM;
	}

	// The guest's cache holds exactly what the host advertises, once the host has a session, and nothing after Delete.
	void CheckRoomSeesTheAdvert() {
		if (!session_ || !guest_.bridge.connected()) return;   // no session yet, or the guest has left the room
		std::optional<link::SessionRecord> advert = host_.context.sessions->AdvertOf(session_);
		std::vector<RemoteSession> seen = guest_.context.sessions->RoomSessions();
		if (deleted_ || !advert) {
			if (!seen.empty()) Fail("the guest still sees a session the host withdrew");
			return;
		}
		if (seen.size() != 1 || seen[0].hostSeat != host_.Self().seat || !SameRecord(seen[0].record, *advert)) {
			Fail("the guest's cached session differs from the host's advertisement");
		}
	}

	// --- the rest of the room, and the host's unlogged socket calls ------------------------------------------------

	void Trace(const std::string& text) {
		const std::vector<std::string> w = Words(text);
		auto is = [&](std::initializer_list<const char*> words) {
			if (w.size() < words.size()) return false;
			size_t i = 0;
			for (const char* word : words) {
				if (*word && w[i] != word) return false;
				++i;
			}
			return true;
		};
		if (is({"guest", "joins"})) {
			GuestJoins();
		} else if (is({"guest", "send", ""})) {
			GuestSend(static_cast<size_t>(Number(w[2])));
		} else if (is({"guest", "leaves"})) {
			guest_.bridge.BreakLink();
			hub_.Pump();
		} else if (is({"host", "getpeername", "", ""})) {
			const SOCKET s = Socket(w[2]);
			const int times = std::atoi(w[3].c_str() + 1);
			host_.On([&] {
				for (int i = 0; i < times; ++i) {
					sockaddr_in named{};
					INT len = sizeof named;
					CHECK_EQ(api::XSocketGetPeerName(s, reinterpret_cast<sockaddr*>(&named), &len), 0);
					CHECK_EQ(named.sin_addr.s_addr, guest_.Self().ina.s_addr);
				}
			});
		} else if (is({"host", "select", "", "write"})) {
			const SOCKET s = Socket(w[2]);
			host_.On([&] {
				fd_set writable;
				FD_ZERO(&writable);
				FD_SET(s, &writable);
				const timeval zero{0, 0};
				CHECK_EQ(api::XSocketSelect(0, nullptr, &writable, nullptr, &zero), 1);
			});
		} else if (is({"host", "recv", "", "reset"})) {
			const SOCKET s = Socket(w[2]);
			char buf[64];
			CHECK_EQ(host_.On([&] { return api::XSocketRecv(s, buf, sizeof buf, 0); }), SOCKET_ERROR);
			CHECK_EQ(host_.LastError(), WSAECONNRESET);   // the game's "TCP lost connection"
		} else if (is({"host", "recv", "", ""})) {
			HostRecv(Socket(w[2]), static_cast<size_t>(Number(w[3])));
		} else if (is({"host", "send", "", ""})) {
			const SOCKET s = Socket(w[2]);
			std::vector<uint8_t> all;
			for (size_t i = 3; i < w.size(); ++i) {
				const std::vector<uint8_t> bytes = Pattern(static_cast<size_t>(Number(w[i])), static_cast<uint8_t>(i));
				CHECK_EQ(host_.On([&] {
					return api::XSocketSend(s, reinterpret_cast<const char*>(bytes.data()), static_cast<INT>(bytes.size()), 0);
				}), static_cast<INT>(bytes.size()));
				all.insert(all.end(), bytes.begin(), bytes.end());
			}
			if (Recv(guest_, guestDial_, all.size()) != all) Fail("the guest did not get the host's bytes whole and in order");
		} else if (is({"battle", "", "frames"})) {
			Battle(static_cast<uint32_t>(Number(w[1])));
		} else {
			Fail("unknown trace step");
		}
	}

	// ONLINE_FLOW §8 "search / join", as far as xlive sees it: the game's Search query (0x800A=1 and 0x800B=1 for
	// Endless, the version property) finds the host, the join-form Create takes its XSESSION_INFO, QoS answers at
	// once, and the lobby connection opens with the 281-byte JoinRequest right behind the connect.
	void GuestJoins() {
		guest_.On([&] {
			XUSER_CONTEXT contexts[2] = {{kContextGameType, 1}, {kContextGameMode, 1}};
			XUSER_PROPERTY version{};
			version.dwPropertyId = kPropertyVersion;
			version.value.type = XUSER_DATA_TYPE_INT32;
			version.value.nData = static_cast<LONG>(kVersion);
			DWORD cb = 0;
			CHECK_EQ(api::XSessionSearchEx(3, 0, 10, 1, 1, 2, &version, contexts, &cb, nullptr, nullptr),
				kErrorInsufficientBuffer);
			std::vector<uint8_t> buffer(cb);
			auto* header = reinterpret_cast<XSESSION_SEARCHRESULT_HEADER*>(buffer.data());
			XOVERLAPPED ov{};
			CHECK_EQ(api::XSessionSearchEx(3, 0, 10, 1, 1, 2, &version, contexts, &cb, header, &ov), kErrorIoPending);
			if (header->dwSearchResults != 1) Fail("the guest's Search does not find the host's session");
			XSESSION_INFO joined = header->pResults[0].info;
			CHECK(joined.sessionID == info_.sessionID);

			HANDLE session = nullptr;
			std::memset(&ov, 0, sizeof ov);
			CHECK_EQ(api::XSessionCreate(0x2E, 0, 2, 0, nullptr, &joined, &ov, &session), kErrorIoPending);
			const DWORD user0 = 0;
			CHECK_EQ(api::XSessionJoinLocal(session, 1, &user0, nullptr, &ov), kErrorIoPending);

			const XNADDR* addresses[1] = {&joined.hostAddress};
			const XNKID* ids[1] = {&joined.sessionID};
			const XNKEY* keys[1] = {&joined.keyExchangeKey};
			XNQOS* qos = nullptr;
			CHECK_EQ(api::XNetQosLookup(1, addresses, ids, keys, 0, nullptr, nullptr, 8, 0x8000, 0, nullptr, &qos), 0);
			CHECK_EQ(qos->cxnqosPending, 0u);
			CHECK((qos->axnqosinfo[0].bFlags & 3) == 3);   // contacted and complete
			CHECK_EQ(api::XNetQosRelease(qos), 0);

			IN_ADDR hostIna{};
			CHECK_EQ(api::XNetXnAddrToInAddr(&joined.hostAddress, &joined.sessionID, &hostIna), 0);
			CHECK_EQ(hostIna.s_addr, host_.Self().ina.s_addr);
			guestBattle_ = Open(SOCK_DGRAM, kIpprotoVdp);
			guestDial_ = Open(SOCK_STREAM, IPPROTO_TCP);
			sockaddr_in to{};
			to.sin_family = AF_INET;
			to.sin_port = htons(kPortGame);
			to.sin_addr = hostIna;
			CHECK_EQ(api::XSocketConnect(guestDial_, reinterpret_cast<const sockaddr*>(&to), sizeof to), SOCKET_ERROR);
			CHECK_EQ(api::XSocketWSAGetLastError(), WSAEWOULDBLOCK);
		});
		GuestSend(281);   // TRACE_SPEC §2.4: the JoinRequest, sent while the connect is still on its way
	}

	SOCKET Open(int type, int protocol) {
		SOCKET s = api::XSocketCreate(AF_INET, type, protocol);
		CHECK(s != INVALID_SOCKET);
		ULONG on = 1;
		CHECK_EQ(api::XSocketIOCTLSocket(s, FIONBIO, &on), 0);
		sockaddr_in local{};
		local.sin_family = AF_INET;
		local.sin_port = htons(kPortGame);
		CHECK_EQ(api::XSocketBind(s, reinterpret_cast<const sockaddr*>(&local), sizeof local), 0);
		return s;
	}

	void GuestSend(size_t size) {
		const std::vector<uint8_t> bytes = Pattern(size, static_cast<uint8_t>(guestToHost_.size()));
		CHECK_EQ(guest_.On([&] {
			return api::XSocketSend(guestDial_, reinterpret_cast<const char*>(bytes.data()), static_cast<INT>(size), 0);
		}), static_cast<INT>(size));
		guestToHost_.insert(guestToHost_.end(), bytes.begin(), bytes.end());
	}

	void HostRecv(SOCKET s, size_t size) {
		if (guestToHost_.size() < size) Fail("the guest sent fewer bytes than the host reads");
		const std::vector<uint8_t> want(guestToHost_.begin(), guestToHost_.begin() + static_cast<ptrdiff_t>(size));
		guestToHost_.erase(guestToHost_.begin(), guestToHost_.begin() + static_cast<ptrdiff_t>(size));
		if (Recv(host_, s, size) != want) Fail("the host did not get the guest's bytes whole and in order");
	}

	// Reads size bytes the game's way (non-blocking, a 4000-byte RecvBuffer), pumping the hub without moving the clock.
	std::vector<uint8_t> Recv(Member& m, SOCKET s, size_t size) {
		std::vector<uint8_t> got;
		char buf[4000];
		for (int idle = 0; got.size() < size && idle < 3; ++idle) {
			for (;;) {
				const INT n = m.On([&] { return api::XSocketRecv(s, buf, static_cast<INT>((std::min)(sizeof buf, size - got.size())), 0); });
				if (n <= 0) break;
				got.insert(got.end(), buf, buf + n);
				idle = 0;
			}
			hub_.Pump();
		}
		return got;
	}

	// The VDP input stream of `frames` frames on :1000 both ways, one packet a frame each (TRACE_SPEC §3), each read
	// back on the far side with the sender's address. The clock runs kFrameMs a frame; the next line's ms must come
	// after the battle.
	void Battle(uint32_t frames) {
		const uint32_t first = frame_;
		frame_ += frames;
		CHECK(battle_ != INVALID_SOCKET && guestBattle_ != INVALID_SOCKET);
		auto send = [&](Member& from, SOCKET s, const Member& peer, uint8_t slot, uint32_t frame) {
			const std::vector<uint8_t> p = InputPacket(slot, frame);
			sockaddr_in addr{};
			addr.sin_family = AF_INET;
			addr.sin_port = htons(kPortGame);
			addr.sin_addr = peer.Self().ina;
			CHECK_EQ(from.On([&] {
				return api::XSocketSendTo(s, reinterpret_cast<const char*>(p.data()), static_cast<INT>(p.size()), 0,
					reinterpret_cast<const sockaddr*>(&addr), sizeof addr);
			}), static_cast<INT>(p.size()));
			return p;
		};
		auto recv = [&](Member& at, SOCKET s, const Member& peer, const std::vector<uint8_t>& want) {
			char buf[1500];
			sockaddr_in from{};
			INT fromlen = sizeof from;
			const INT n = at.On([&] { return api::XSocketRecvFrom(s, buf, sizeof buf, 0, reinterpret_cast<sockaddr*>(&from), &fromlen); });
			if (n != static_cast<INT>(want.size()) || std::memcmp(buf, want.data(), want.size()) != 0) {
				Fail("a battle packet did not arrive whole (got " + std::to_string(n) + ")");
			}
			CHECK_EQ(from.sin_addr.s_addr, peer.Self().ina.s_addr);
			CHECK_EQ(ntohs(from.sin_port), kPortGame);
		};
		for (uint32_t frame = first; frame < first + frames; ++frame) {
			const std::vector<uint8_t> up = send(guest_, guestBattle_, host_, 1, frame);
			const std::vector<uint8_t> down = send(host_, battle_, guest_, 0, frame);
			hub_.Pump();
			recv(host_, battle_, guest_, up);
			recv(guest_, guestBattle_, host_, down);
			hub_.Advance(kFrameMs);
		}
	}

	FakeHub hub_{7};
	Member host_{hub_, kHostXuid, "E2E-0"};
	Member guest_{hub_, kGuestXuid, "E2E-1"};
	std::vector<Step> steps_;
	std::vector<std::string> expected_;
	const Step* step_ = nullptr;
	size_t seen_ = 0;
	size_t consumed_ = 0;
	bool print_ = false;
	std::map<std::string, std::string> text_;
	std::map<std::string, uintptr_t> values_;
	HANDLE session_ = nullptr;
	XSESSION_INFO info_{};
	bool deleted_ = false;
	SOCKET battle_ = INVALID_SOCKET;
	uint32_t frame_ = 0x100;   // the trace's first battle frames are around 0x121
	SOCKET guestDial_ = INVALID_SOCKET;
	SOCKET guestBattle_ = INVALID_SOCKET;
	std::deque<uint8_t> guestToHost_;
};

} // namespace

int main() {
	Replay replay;
	replay.Load(std::string(SFXT_TRACE_DATA_DIR) + "/host-sequence.txt");
	replay.Run();
	std::printf("SfxtXliveTraceReplay: ok (%zu steps)\n", replay.steps());
	return 0;
}
