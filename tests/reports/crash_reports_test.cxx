// SfxtCrashReports (package CR): every SFXT_CRASH_TEST kind reaches a Bugsink-compatible sink, with no network.
// The sink is this process: an HTTP server on 127.0.0.1 that takes what Sentry's SDK and crashpad post (envelopes to
// /api/<project>/envelope/, crashpad's multipart minidumps to /api/<project>/minidump/, gzip or not) and answers 200.
// Each kind runs in a fresh data folder: SfxtCrashHost loads the built SfxtSidecar.dll with the kind in its environment
// and SFXT_REPORTS_DSN pointing here; the launcher's kind runs the built launcher, then a host that sends what it left
// in reports\pending. A kind passes when a request carries its markers, and a minidump ("MDMP") where it makes one.
// The symbolised stack is checked by hand in Bugsink (BUILD_PLAN CR).
//   SfxtCrashReportsTest [kind...]   (no argument: every kind)
#include "test_support.hxx"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <shellapi.h>
#include <zlib.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

struct Request {
	std::string path, body;
};

std::mutex g_lock;
std::vector<Request> g_requests;

std::string Lower(std::string s) {
	for (char& c : s) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
	return s;
}

std::string Header(const std::string& head, const char* name) {
	const std::string low = Lower(head);
	const size_t at = low.find("\r\n" + Lower(name) + ":");
	if (at == std::string::npos) return {};
	size_t start = at + 3 + strlen(name);
	while (start < head.size() && head[start] == ' ') ++start;
	return head.substr(start, head.find("\r\n", start) - start);
}

std::string Gunzip(const std::string& in) {
	z_stream z{};
	if (inflateInit2(&z, 16 + MAX_WBITS) != Z_OK) return in;
	std::string out;
	char buffer[1 << 16];
	z.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(in.data()));
	z.avail_in = static_cast<uInt>(in.size());
	int r;
	do {
		z.next_out = reinterpret_cast<Bytef*>(buffer);
		z.avail_out = sizeof buffer;
		r = inflate(&z, Z_NO_FLUSH);
		out.append(buffer, sizeof buffer - z.avail_out);
	} while (r == Z_OK);
	inflateEnd(&z);
	return out;
}

// One request: its head, then a Content-Length body or a chunked one.
void Serve(SOCKET s) {
	std::string data;
	char buffer[1 << 16];
	auto more = [&] {
		const int n = recv(s, buffer, sizeof buffer, 0);
		if (n <= 0) return false;
		data.append(buffer, n);
		return true;
	};
	size_t headEnd;
	while ((headEnd = data.find("\r\n\r\n")) == std::string::npos)
		if (!more()) return closesocket(s), void();
	const std::string head = data.substr(0, headEnd + 2);
	std::string body = data.substr(headEnd + 4);
	if (Lower(Header(head, "Transfer-Encoding")).find("chunked") != std::string::npos) {
		std::string decoded;
		for (size_t at = 0;;) {
			size_t line;
			while ((line = body.find("\r\n", at)) == std::string::npos) {
				const int n = recv(s, buffer, sizeof buffer, 0);
				if (n <= 0) goto done;
				body.append(buffer, n);
			}
			const size_t size = strtoul(body.substr(at, line - at).c_str(), nullptr, 16);
			while (body.size() < line + 2 + size + 2) {
				const int n = recv(s, buffer, sizeof buffer, 0);
				if (n <= 0) goto done;
				body.append(buffer, n);
			}
			if (!size) break;
			decoded.append(body, line + 2, size);
			at = line + 2 + size + 2;
		}
	done:
		body = decoded;
	} else {
		const size_t length = strtoul(Header(head, "Content-Length").c_str(), nullptr, 10);
		while (body.size() < length) {
			const int n = recv(s, buffer, sizeof buffer, 0);
			if (n <= 0) break;
			body.append(buffer, n);
		}
	}
	if (Lower(Header(head, "Content-Encoding")).find("gzip") != std::string::npos) body = Gunzip(body);
	Request r;
	r.path = head.substr(0, head.find("\r\n"));
	r.body = std::move(body);
	// SFXT_CRASH_TEST_SAVE=<folder>: each request's body kept there, to look at (or replay to a real Bugsink by hand).
	if (const char* save = getenv("SFXT_CRASH_TEST_SAVE"); save && *save) {
		static std::atomic<int> n;
		const std::string file = std::string(save) + "\\request-" + std::to_string(++n) + ".bin";
		if (FILE* f = fopen(file.c_str(), "wb")) {
			fwrite(r.path.data(), 1, r.path.size(), f);
			fwrite("\n", 1, 1, f);
			fwrite(r.body.data(), 1, r.body.size(), f);
			fclose(f);
		}
	}
	{
		std::lock_guard<std::mutex> lock(g_lock);
		g_requests.push_back(std::move(r));
	}
	const char reply[] = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: 45\r\nConnection: close\r\n\r\n"
	                     "{\"id\":\"00000000000000000000000000000000\"} ";
	send(s, reply, static_cast<int>(sizeof reply - 1), 0);
	shutdown(s, SD_SEND);
	closesocket(s);
}

int StartSink() {
	WSADATA wsa;
	WSAStartup(MAKEWORD(2, 2), &wsa);
	SOCKET listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	sockaddr_in addr{};
	addr.sin_family = AF_INET;
	addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	CHECK(bind(listener, reinterpret_cast<sockaddr*>(&addr), sizeof addr) == 0);
	CHECK(listen(listener, 16) == 0);
	int size = sizeof addr;
	getsockname(listener, reinterpret_cast<sockaddr*>(&addr), &size);
	std::thread([listener] {
		for (;;) {
			const SOCKET s = accept(listener, nullptr, nullptr);
			if (s == INVALID_SOCKET) return;
			std::thread(Serve, s).detach();
		}
	}).detach();
	return ntohs(addr.sin_port);
}

// CMake's paths have forward slashes, which LoadLibraryEx's altered search path does not take.
std::wstring Wide(const std::string& s) {
	std::wstring w(s.begin(), s.end());
	std::replace(w.begin(), w.end(), L'/', L'\\');
	return w;
}

// This process's environment with `set` laid over it (empty values removed), as a CreateProcess block.
std::wstring Environment(const std::map<std::wstring, std::wstring>& set) {
	std::map<std::wstring, std::wstring, bool (*)(const std::wstring&, const std::wstring&)> vars(
		[](const std::wstring& a, const std::wstring& b) { return _wcsicmp(a.c_str(), b.c_str()) < 0; });
	wchar_t* block = GetEnvironmentStringsW();
	for (const wchar_t* at = block; *at; at += wcslen(at) + 1) {
		const std::wstring entry = at;
		const size_t eq = entry.find(L'=', 1);
		if (eq != std::wstring::npos) vars[entry.substr(0, eq)] = entry.substr(eq + 1);
	}
	FreeEnvironmentStringsW(block);
	for (const auto& [k, v] : set) {
		if (v.empty()) vars.erase(k);
		else vars[k] = v;
	}
	std::wstring out;
	for (const auto& [k, v] : vars) out += k + L"=" + v + L'\0';
	return out + L'\0';
}

DWORD Run(const std::wstring& exe, const std::wstring& args, const std::map<std::wstring, std::wstring>& env, DWORD timeoutMs) {
	std::wstring cmd = L"\"" + exe + L"\" " + args;
	std::wstring block = Environment(env);
	STARTUPINFOW si{sizeof si};
	PROCESS_INFORMATION pi{};
	if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_UNICODE_ENVIRONMENT | CREATE_NO_WINDOW, block.data(),
	                    nullptr, &si, &pi)) {
		std::fprintf(stderr, "could not start %ls (error %lu)\n", exe.c_str(), GetLastError());
		std::exit(1);
	}
	CloseHandle(pi.hThread);
	if (WaitForSingleObject(pi.hProcess, timeoutMs) != WAIT_OBJECT_0) TerminateProcess(pi.hProcess, 99);
	DWORD code = 0;
	GetExitCodeProcess(pi.hProcess, &code);
	CloseHandle(pi.hProcess);
	return code;
}

struct Kind {
	const char* name;
	bool dump;                        // the report carries a minidump
	std::vector<const char*> markers; // every one is in the request's body
};

const std::vector<Kind>& Kinds() {
	static const std::vector<Kind> kinds = {
		{"access", true, {"crash_test", "access"}},       // crashpad's: its event is msgpack, the tag's bytes as they are
		{"stack", true, {"crash_test", "stack"}},
		{"purecall", true, {"\"kind\":\"pure virtual call\""}},
		{"invalid-parameter", true, {"\"kind\":\"invalid parameter\""}},
		{"abort", true, {"\"kind\":\"abort\""}},
		{"terminate", true, {"\"kind\":\"abort\"", "std::terminate"}},
		{"oom", true, {"\"kind\":\"out of memory\"", "operator new("}},
		{"hang", true, {"\"kind\":\"hang\"", "the self-test's sleeping thread"}},
		{"ggpo-assert", true, {"\"kind\":\"ggpo assertion\"", "self-test assertion"}},
		{"desync", false, {"\"kind\":\"desync\"", "desync: state SelfTest 00112233", "\"desync_frame\":\"120\""}},
		{"xlive-misuse", false, {"\"kind\":\"xlive misuse\"", "XGetOverlappedResult (ordinal 1083) -> 0x00000057"}},
		{"xlive-ordinal", false, {"\"kind\":\"xlive misuse\"", "GetProcAddress(xlive.dll, ordinal 9)"}},
		{"bridge-panic", true, {"\"kind\":\"bridge panic\"", "SFXT_CRASH_TEST=bridge-panic"}},
		{"bridge-exit", false, {"\"kind\":\"bridge exit\"", "the bridge exited with 3"}},
		{"launcher", true, {"\"kind\":\"launcher\"", "\"pending_from\":\"SfxtLauncher.exe\""}},
	};
	return kinds;
}

// Every report also names the build: the commit, the run, the lobby path and the game's hash.
const char* const kContext[] = {"\"commit\":\"", "\"run\":\"", "\"lobby\":\"hooks\"", "\"game_sha\":\""};

// Its markers, its dump, and (for the events this SDK writes as JSON; crashpad's are msgpack) the build's context.
bool Matches(const Request& r, const Kind& k) {
	for (const char* m : k.markers)
		if (r.body.find(m) == std::string::npos) return false;
	if (k.markers[0][0] == '"')
		for (const char* c : kContext)
			if (r.body.find(c) == std::string::npos) return false;
	return !k.dump || r.body.find("MDMP") != std::string::npos;
}

void Remove(const std::wstring& dir) {
	std::wstring from = dir + L'\0';
	SHFILEOPSTRUCTW op{};
	op.wFunc = FO_DELETE;
	op.pFrom = from.c_str();
	op.fFlags = FOF_NO_UI;
	SHFileOperationW(&op);
}

} // namespace

int wmain(int argc, wchar_t** argv) {
	SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
	const std::wstring sidecar = Wide(SFXT_SIDECAR_DLL), host = Wide(SFXT_CRASH_HOST), launcher = Wide(SFXT_LAUNCHER_EXE),
	                   bridge = Wide(SFXT_BRIDGE_EXE);
	const bool haveBridge = GetFileAttributesW(bridge.c_str()) != INVALID_FILE_ATTRIBUTES;
	const int port = StartSink();
	const std::wstring dsn = L"http://0123456789abcdef0123456789abcdef@127.0.0.1:" + std::to_wstring(port) + L"/3";
	wchar_t temp[MAX_PATH];
	GetTempPathW(MAX_PATH, temp);
	const std::wstring root = std::wstring(temp) + L"sfxt-crash-reports-" + std::to_wstring(GetCurrentProcessId());
	CreateDirectoryW(root.c_str(), nullptr);

	int failed = 0, ran = 0;
	for (const Kind& kind : Kinds()) {
		if (argc > 1 && std::none_of(argv + 1, argv + argc, [&](const wchar_t* a) { return Wide(kind.name) == a; })) continue;
		const bool bridgeKind = !strncmp(kind.name, "bridge-", 7);
		if (bridgeKind && !haveBridge) {
			std::printf("SKIP %s: no %ls (scripts\\build.ps1 builds it)\n", kind.name, bridge.c_str());
			continue;
		}
		++ran;
		const std::wstring data = root + L"\\" + Wide(kind.name);
		CreateDirectoryW(data.c_str(), nullptr);
		std::map<std::wstring, std::wstring> env = {
			{L"SFXT_DATA_DIR", data}, {L"APPDATA", data + L"\\appdata"}, {L"SFXT_REPORTS_DSN", dsn}, {L"SFXT_PATCH", L"0"},
			{L"SFXT_CRASH_TEST", Wide(kind.name)}, {L"SFXT_CRASH_TEST_BRIDGE", bridge}, {L"SFXT_REPORTS", L""},
			{L"SFXT_REPORTS_PENDING", L""}, {L"SFXT_LOBBY", L""}, {L"SFXT_XLIVE", L""}, {L"RUST_BACKTRACE", L""}};
		size_t before;
		{
			std::lock_guard<std::mutex> lock(g_lock);
			before = g_requests.size();
		}
		const auto start = std::chrono::steady_clock::now();
		DWORD code;
		if (!strcmp(kind.name, "launcher")) {
			code = Run(launcher, L"", env, 30000);
			std::printf("  launcher exited 0x%08lx\n", code);
			env[L"SFXT_CRASH_TEST"] = L"pending";
		}
		code = Run(host, L"\"" + sidecar + L"\"", env, 90000);
		bool found = false;
		std::string paths;
		for (int wait = 0; wait < 600 && !found; ++wait) { // up to 60 s more: crashpad's handler uploads after the crash
			{
				std::lock_guard<std::mutex> lock(g_lock);
				for (size_t i = before; i < g_requests.size() && !found; ++i) found = Matches(g_requests[i], kind);
			}
			if (!found) Sleep(100);
		}
		{
			std::lock_guard<std::mutex> lock(g_lock);
			for (size_t i = before; i < g_requests.size(); ++i) paths += " [" + g_requests[i].path + ", " + std::to_string(g_requests[i].body.size()) + " bytes]";
		}
		const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
		std::printf("%s %s (host exited 0x%08lx, %.1f s; requests:%s)\n", found ? "PASS" : "FAIL", kind.name, code, seconds,
		            paths.empty() ? " none" : paths.c_str());
		if (!found) {
			++failed;
			std::printf("  its log: %ls\\sfxt.log\n", data.c_str());
		}
	}
	if (!failed) Remove(root);
	std::printf("%d of %d kinds reached the sink\n", ran - failed, ran);
	return failed ? 1 : 0;
}
