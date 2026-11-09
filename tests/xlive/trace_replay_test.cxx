// SfxtXliveTraceReplay (BUILD_PLAN §3 M1; PIVOT_SF4_STYLE.md): the game's call order from boot to the main menu and on
// to its exit, from the XLLN trace (TRACE_SPEC §2), kept as an I10 xlive.log in data/boot-sequence.txt and replayed
// against the xlive core on the fake hub. Each `xlive:` line is one call the game makes, with its arguments and the
// answer the trace saw; the core must answer the same and log exactly that line, stamp included (the fake clock is
// moved to each line's ms first). `link` lines are only expected, since nothing calls them.
//
// The trace's Endless lobby (sessions, the guest's join, the lobby's TCP and the battle's VDP) was the game's online
// flow, which is gone: only a guard that its first session calls fail stays in the file.
//
// Handles in the file are names: the value an `-> h` gives is bound to the handle the core returned, and every later
// line has it substituted. The names in boot-sequence.txt are still the values the core returns today (0x1000,
// E3000001, ...), so that substitution is the identity and a renumbering is not yet exercised.
//
// SFXT_TRACE_PRINT=1 prints every line the game's xlive logs, for writing a new sequence.
#include "Sockets.hxx"
#include "test_support.hxx"
#include "user_peer.hxx"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#ifndef SFXT_TRACE_DATA_DIR
#define SFXT_TRACE_DATA_DIR "tests/xlive/data"
#endif

using namespace xlive;
using xlive::fake::FakeHub;

namespace {

constexpr uint64_t kGameXuid = 0x00090000E2E00000ull;

// One xlive with both modules, as XD's DllMain makes the process's.
struct Member {
	Member(FakeHub& hub, uint64_t xuid, const char* name) : bridge(hub) {
		context.id.xuid = xuid;
		context.id.name = name;
		context.log.SetSink([this](const std::string& line) { lines.push_back(line); });
		CreateUserModule(context);
		CreateSocketModule(context);
	}
	~Member() {
		context.Stop();
		DestroySocketModule(context.sockets);
		DestroyUserModule(context.users);
	}
	Member(const Member&) = delete;
	Member& operator=(const Member&) = delete;

	template <typename F>
	auto On(F f) {
		Context::Scope scope(context);
		return f();
	}
	MemberRecord Self() const { return *context.members.Self(); }

	fake::FakeTransport bridge;
	Context context;
	std::vector<std::string> lines;
};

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
	std::string text;      // after "xlive: "
	size_t expected = 0;   // the index of its line among the expected lines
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
			int at = 0;
			CHECK(std::sscanf(line.c_str(), "[%u] xlive: %n", &step.ms, &at) == 1 && at > 0);
			step.text = line.substr(static_cast<size_t>(at));
			step.expectedOnly = Words(step.text).at(0) == "link";
			step.expected = expected_.size();
			expected_.push_back(line);
			steps_.push_back(step);
		}
		CHECK(!steps_.empty());
	}

	void Run() {
		for (const Step& step : steps_) {
			step_ = &step;
			CHECK(step.ms >= hub_.now());
			hub_.Advance(step.ms - hub_.now());
			if (!step.expectedOnly) game_.On([&] { Call(step.text); });
			hub_.Pump();
			Compare();
			// A call logs its own line; a `link` line only has to come in order, from a later step.
			if (!step.expectedOnly && consumed_ <= step.expected) Fail("the game's xlive logged no line for this step");
		}
		if (consumed_ != expected_.size()) Fail("the file expects more lines than the game's xlive logged");
	}

	size_t steps() const { return steps_.size(); }

private:
	[[noreturn]] void Fail(const std::string& why) {
		std::fprintf(stderr, "boot-sequence.txt line %d: %s\n  step: %s\n", step_ ? step_->line : 0, why.c_str(),
			step_ ? step_->text.c_str() : "");
		std::exit(1);
	}

	// Every line logged since the last step, against the file's next expected lines in order.
	void Compare() {
		for (; seen_ < game_.lines.size(); ++seen_) {
			const std::string& actual = game_.lines[seen_];
			if (print_) std::printf("%s\n", actual.c_str());
			if (consumed_ == expected_.size()) Fail("the game's xlive logged a line the file does not expect: " + actual);
			const std::string want = Substitute(expected_[consumed_]);
			if (want != actual) Fail("expected\n    " + want + "\n  the game's xlive logged\n    " + actual);
			++consumed_;
		}
	}

	std::string Substitute(const std::string& line) const {
		std::string out;
		for (const std::string& w : Words(line)) {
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

	// One call of the game's, made from its line's name and arguments.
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
			// DllMain's (src/xlive/dll/DllMain.cxx, covered by tests/xlive/dll_test.cxx), so the test prints it.
			game_.context.log.Printf("XLiveInitializeEx -> 0");
			game_.context.Start(game_.bridge);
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
		} else if (name == "XSocketListen") {
			CHECK_EQ(std::sscanf(args, " %63s port %u backlog %d", token, &a, &d), 3);
			Expect(static_cast<unsigned>(api::XSocketListen(Socket(token), d)), text);
		} else if (name == "XSocketClose") {
			CHECK_EQ(std::sscanf(args, " %63s", token), 1);
			Expect(static_cast<unsigned>(api::XSocketClose(Socket(token))), text);
		} else if (name == "XNetGetTitleXnAddr") {
			XNADDR xna{};
			Expect(api::XNetGetTitleXnAddr(&xna), text);
			CHECK(xna == game_.Self().xnaddr);
		} else if (name == "XSessionCreate") {
			CHECK_EQ(std::sscanf(args, " flags 0x%x public %u private %u host %d", &a, &b, &c, &d), 4);
			XOVERLAPPED ov{};
			XSESSION_INFO info{};
			ULONGLONG nonce = 0;
			HANDLE session = nullptr;
			Expect(api::XSessionCreate(a, 0, b, c, &nonce, &info, &ov, &session), text);
			CHECK_EQ(session, INVALID_HANDLE_VALUE);
			CHECK_EQ(static_cast<DWORD>(ov.InternalLow), DWORD{ERROR_SUCCESS});   // failed before it ran
		} else if (name == "XSessionSearchEx") {
			CHECK_EQ(std::sscanf(args, " proc %u results %u", &a, &b), 2);
			DWORD cb = 0;
			Expect(api::XSessionSearchEx(a, 0, b, 1, 0, 0, nullptr, nullptr, &cb, nullptr, nullptr), text);
		} else if (name == "XCloseHandle") {
			CHECK_EQ(std::sscanf(args, " %63s", token), 1);
			Expect(api::XCloseHandle(reinterpret_cast<HANDLE>(Value(token))) ? 1u : 0u, text);
		} else {
			Fail("no replay for " + name);
		}
	}

	FakeHub hub_{7};
	Member game_{hub_, kGameXuid, "E2E-0"};
	std::vector<Step> steps_;
	std::vector<std::string> expected_;
	const Step* step_ = nullptr;
	size_t seen_ = 0;
	size_t consumed_ = 0;
	bool print_ = false;
	std::map<std::string, std::string> text_;
	std::map<std::string, uintptr_t> values_;
};

} // namespace

int main() {
	Replay replay;
	replay.Load(std::string(SFXT_TRACE_DATA_DIR) + "/boot-sequence.txt");
	replay.Run();
	std::printf("SfxtXliveTraceReplay: ok (%zu steps)\n", replay.steps());
	return 0;
}
