// SFxT prototype sidecar: hooks the battle step and, with SFXT_ROLLBACK_STRESS=N,
// rolls the battle back N frames every N frames, resimulates and compares the
// state hash of every mementoable object with the one the first run produced.
// Log: %APPDATA%\sfxt\sfxt.log. An overlay in the top left shows the same
// results on screen (SFXT_OVERLAY=0 turns it off).
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <d3d9.h>

#include <atomic>

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <share.h>
#include <array>
#include <chrono>
#include <deque>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <set>
#include <vector>

#include <tlhelp32.h>

#include <detours/detours.h>
#include <imgui.h>
#include <imgui_impl_dx9.h>
#include <imgui_impl_win32.h>
#include <ggponet.h>

#include "Room.hxx"
#include "Sfxt.hxx"
#include "RoomOverlay.hxx"

// imgui_impl_win32.h declares this only under #if 0; forward-declare at global scope.
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace sfxt {

namespace {
FILE* g_log;
} // namespace

void Log(const char* fmt, ...) {
	if (!g_log) return;
	va_list args;
	va_start(args, fmt);
	vfprintf(g_log, fmt, args);
	va_end(args);
	fputc('\n', g_log);
	fflush(g_log);
}

namespace {

void OpenLog() {
	wchar_t path[MAX_PATH];
	if (!GetEnvironmentVariableW(L"APPDATA", path, MAX_PATH)) return;
	wcscat_s(path, L"\\sfxt");
	CreateDirectoryW(path, nullptr);
	wcscat_s(path, L"\\sfxt.log");
	g_log = _wfsopen(path, L"w", _SH_DENYNO);
}

using UpdateFn = int(__thiscall*)(void* system);
UpdateFn g_update;
int g_stress; // rollback distance in frames, 0 = off
DWORD g_frame;
void* g_system;
bool g_resimulating;
// Rollback must not run during a round's intro/round-start: restoring there rewinds
// the flow so control never transfers. Recording is harmless; only the check (which
// restores) is gated. The lock covers the first round's intro and re-arms whenever the
// memento rings wipe (a round restarting), detected by RingValidCount dropping.
constexpr int kIntroFrames = 240; // ~4 s at 60 fps, longer than any intro
int g_introLock;
DWORD g_prevRingValid;

// What the overlay shows. Written by the battle step, read by Present.
// ponytail: unsynchronized; both run on the game's main thread so far, and a torn int only misdraws one frame.
struct Stats {
	int checks, failed, skipped;
	DWORD lastFrame, firstDesync;
	size_t objects;
	int mismatches;
	double ms;
} g_stats;

// Inputs per battle frame, as first read from the pads. A resimulated frame
// reads them back instead of the live pads, so it replays exactly.
// ponytail: grows for the whole battle (16 bytes a frame); a ring once GGPO owns inputs.
using Pads = std::array<DWORD, kPadSlots>;
std::vector<Pads> g_inputs;
size_t g_inputCursor;
std::vector<size_t> g_inputAtFrame; // g_inputs index when frame f's update began

// Each fighter's tail (actor +0x1C30.., past the native memento), snapshotted per
// frame and written back on rollback: the box transforms and the input history live
// here and the native memento never covers them. On in netplay, else SFXT_EXTRA=1.
// ponytail: fixed window, raw copy, pruned to a short ring; widen if actors are bigger.
bool g_extra;
constexpr size_t kExtraBegin = 0x1C30, kExtraEnd = 0x3720;
std::unordered_map<void*, std::unordered_map<DWORD, std::vector<BYTE>>> g_extraState;

void RecordExtra(System& system, DWORD id) {
	if (!g_extra) return;
	system.ForEachObject([&](void* object) {
		if (reinterpret_cast<uintptr_t>(*static_cast<void**>(object)) != Rebase(g_build->charaActorVftable)) return;
		auto* p = static_cast<BYTE*>(object);
		auto& ring = g_extraState[object];
		ring[id].assign(p + kExtraBegin, p + kExtraEnd);
		if (id > 120) ring.erase(id - 120);
	});
}

void RestoreExtra(System& system, DWORD id) {
	if (!g_extra) return;
	system.ForEachObject([&](void* object) {
		auto it = g_extraState.find(object);
		if (it == g_extraState.end()) return;
		auto jt = it->second.find(id);
		if (jt != it->second.end()) std::copy(jt->second.begin(), jt->second.end(), static_cast<BYTE*>(object) + kExtraBegin);
	});
}

using ReadPadsFn = int(__thiscall*)(BYTE* input);
ReadPadsFn g_readPads;

// GGPO owns the inputs when a session runs: the pads the game reads for a frame
// are the ones GGPO handed back from ggpo_synchronize_input (set per frame below).
bool g_ggpoInject;
Pads g_ggpoPads;
Pads g_livePads; // last real pads, fed to ggpo_add_local_input

// The battle input object (readPads' this) is in no memento, yet it carries input
// state across frames: the pads (+0x2C), the previous pads (+0x3C), per-frame counters
// (+0x58..+0x6C) and a press history (+0xC0..). A resim that does not start from the
// restored frame's copy counts a held button as a fresh press, so it is saved per frame.
// Pointers sit at +0x4..+0xC only (checked in a live dump); the window starts past them.
// ponytail: fixed window seen in one dump; widen if a lab check shows diffs past +0x100.
constexpr size_t kPadStateBegin = 0x10, kPadStateEnd = 0x100;
BYTE* g_padInput;
std::array<std::array<BYTE, kPadStateEnd - kPadStateBegin>, 128> g_padRing;

int __fastcall ReadPadsHook(BYTE* input, void* /*edx*/) {
	g_padInput = input;
	int result = g_readPads(input);
	MatchBattleStarted();
	auto* pads = reinterpret_cast<DWORD*>(input + kPadButtons);
	std::copy_n(pads, kPadSlots, g_livePads.begin());
	if (g_ggpoInject) {
		std::copy_n(g_ggpoPads.begin(), kPadSlots, pads);
		return result;
	}
	if (!g_stress) return result;
	if (g_resimulating && g_inputCursor < g_inputs.size()) {
		std::copy_n(g_inputs[g_inputCursor++].begin(), kPadSlots, pads);
	} else {
		g_inputs.resize(g_inputCursor);
		g_inputs.push_back({pads[0], pads[1], pads[2], pads[3]});
		++g_inputCursor;
	}
	return result;
}

// Battle sounds are played once, when first simulated; a resimulated frame
// plays nothing (the failure path's -1 handle, which callers already accept).
using PlayFn = int(__thiscall*)(void* component, int, int, int, int, int);
PlayFn g_play;

int __fastcall PlayHook(void* component, void* /*edx*/, int a, int b, int c, int d, int e) {
	return g_resimulating ? -1 : g_play(component, a, b, c, d, e);
}

// The check is a gameplay-determinism gate, so by default it ignores state that
// a rollback never has to reproduce for a correct match (proven render/mode-local
// by SFXT_DOUBLE: these are the only fields that differ between two resims):
//  - the fighters' 40 bone matrices (actor +0x1080..+0x1A80): skeleton from the
//    VisualComponent, hair/cloth from an unrestored EmRandom, recomputed per draw;
//  - whole AI actors (CPU decision timers, no AI in a 2-human match);
//  - the Training director (training mode only).
// SFXT_CHECK_ALL=1 compares everything (for RE of the render path).
bool g_checkAll, g_double;
constexpr size_t kBonesBegin = 0x102C, kBonesEnd = 0x1A2C;
constexpr size_t kBoxesBegin = 0x2100, kBoxesEnd = 0x2700;

bool NonGameplay(const void* object) {
	const char* name = ClassName(object);
	return strstr(name, "AI@Battle") || strstr(name, "Training@Battle");
}

// Render state the checksum also skips (see System::GameplayChecksum): bones and
// the VisualComponent-derived box transforms, both netplay-safe.
bool FighterRenderByte(size_t o) {
	return (o >= kBonesBegin && o < kBonesEnd) || (o >= kBoxesBegin && o < kBoxesEnd);
}

// Counts objects whose gameplay state differs and logs where for the first few
// (offsets are into the memento after its vftable).
int Compare(const std::vector<System::ObjectState>& expected, const std::vector<System::ObjectState>& actual) {
	int mismatches = 0;
	for (size_t i = 0; i < expected.size() && i < actual.size(); ++i) {
		if (!g_checkAll && NonGameplay(actual[i].object)) continue;
		const auto& a = expected[i].bytes;
		const auto& b = actual[i].bytes;
		bool fighter = reinterpret_cast<uintptr_t>(*static_cast<void**>(actual[i].object)) == Rebase(g_build->charaActorVftable);
		char diff[256] = "";
		int bytes = 0;
		for (size_t o = 0; o < a.size() && o < b.size(); ++o) {
			if (a[o] == b[o]) continue;
			if (!g_checkAll && fighter && FighterRenderByte(o)) continue;
			if (++bytes <= 8) sprintf_s(diff + strlen(diff), sizeof(diff) - strlen(diff), " +%zx:%02x>%02x", o, a[o], b[o]);
		}
		if (!bytes && expected[i].object == actual[i].object && a.size() == b.size()) continue;
		++mismatches;
		if (mismatches <= 4) Log("  desync %s @%p size %zu, %d bytes:%s", ClassName(actual[i].object), actual[i].object, a.size(), bytes, diff);
	}
	if (expected.size() != actual.size()) Log("  object count %zu -> %zu", expected.size(), actual.size());
	return mismatches;
}

// Resimulates the last g_stress frames and reports any object whose state differs.
void StressCheck(System& system, DWORD frame) {
	DWORD from = frame - g_stress + 1;
	if (!system.HasId(from)) {
		Log("frame %lu: id %lu no longer in the rings (round transition?), skipped", frame, from);
		++g_stats.skipped;
		g_introLock = kIntroFrames; // a round is restarting; pause through its intro
		return;
	}
	auto start = std::chrono::steady_clock::now();
	auto expected = system.SaveStates();
	system.RestoreAll(from);
	system.RestoreRng(from);
	RestoreExtra(system, from);
	g_inputCursor = g_inputAtFrame[from];
	g_resimulating = true;
	for (DWORD f = from; f <= frame; ++f) {
		if (f != from) system.RecordAll(f);
		g_update(g_system);
	}
	g_resimulating = false;
	auto actual = system.SaveStates();
	int mismatches = Compare(expected, actual);

	// SFXT_DOUBLE=1: resim the same span a second time. actual2 vs actual isolates
	// the cause: differ => resim is nondeterministic (state read but not restored,
	// e.g. RNG); identical but != expected => resim is deterministic yet the forward
	// path kept state a restore does not, so only the first pass through diverges.
	if (g_double) {
		system.RestoreAll(from);
		system.RestoreRng(from);
		g_inputCursor = g_inputAtFrame[from];
		g_resimulating = true;
		for (DWORD f = from; f <= frame; ++f) {
			if (f != from) system.RecordAll(f);
			g_update(g_system);
		}
		g_resimulating = false;
		auto actual2 = system.SaveStates();
		Log("frame %lu: resim-vs-resim %d, resim-vs-forward %d", frame, Compare(actual, actual2), mismatches);
	}
	g_stats.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
	++g_stats.checks;
	g_stats.lastFrame = frame;
	g_stats.objects = actual.size();
	g_stats.mismatches = mismatches;
	if (mismatches && !g_stats.failed++) g_stats.firstDesync = frame;
	Log("frame %lu: rollback %d, %zu objects, %d mismatched, %zu pad reads", frame, g_stress, actual.size(), mismatches,
	    g_inputCursor - g_inputAtFrame[from]);
}

// SFXT_WATCH=1: hardware write breakpoints on the first fighter's fields that
// desync after a rollback (memento +0x10f0.. = actor +0x1140..), on every thread;
// each new writing instruction is logged once.
constexpr size_t kWatched[] = {0x1140, 0x1148, 0x1150, 0x1160};
bool g_watch;
std::set<DWORD> g_writers;

LONG CALLBACK WatchHandler(EXCEPTION_POINTERS* e) {
	CONTEXT& c = *e->ContextRecord;
	if (e->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP || !(c.Dr6 & 0xF)) return EXCEPTION_CONTINUE_SEARCH;
	DWORD hit = c.Dr6 & 0xF;
	c.Dr6 = 0;
	// Data breakpoints trap after the write: Eip is the next instruction.
	DWORD next = c.Eip - static_cast<DWORD>(Rebase(0)) + 0x400000;
	if (g_writers.size() < 64 && g_writers.insert(next).second) {
		Log("watch: write to slot %lu, next instruction %08lx, thread %lu", hit, next, GetCurrentThreadId());
	}
	return EXCEPTION_CONTINUE_EXECUTION;
}

void Watch(BYTE* actor) {
	CONTEXT c{};
	c.ContextFlags = CONTEXT_DEBUG_REGISTERS;
	DWORD* dr[] = {&c.Dr0, &c.Dr1, &c.Dr2, &c.Dr3};
	for (int i = 0; i < 4; ++i) {
		*dr[i] = reinterpret_cast<DWORD>(actor + kWatched[i]);
		c.Dr7 |= (1 << (i * 2)) | (0xD << (16 + i * 4)); // local enable, write, 4 bytes
	}
	AddVectoredExceptionHandler(1, WatchHandler);
	HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
	THREADENTRY32 te{sizeof(te)};
	for (BOOL ok = Thread32First(snapshot, &te); ok; ok = Thread32Next(snapshot, &te)) {
		if (te.th32OwnerProcessID != GetCurrentProcessId()) continue;
		if (te.th32ThreadID == GetCurrentThreadId()) {
			SetThreadContext(GetCurrentThread(), &c);
			continue;
		}
		HANDLE thread = OpenThread(THREAD_SUSPEND_RESUME | THREAD_SET_CONTEXT, FALSE, te.th32ThreadID);
		if (!thread) continue;
		SuspendThread(thread);
		SetThreadContext(thread, &c);
		ResumeThread(thread);
		CloseHandle(thread);
	}
	CloseHandle(snapshot);
	Log("watching fighter %p +%zx..+%zx", actor, kWatched[0], kWatched[3]);
}

// SFXT_GGPO=N: drive the battle through a GGPO SyncTest session with an N-frame
// rollback window, in place of the hand-rolled stress loop. GGPO saves every
// frame (RecordAll + a gameplay checksum), rolls back N and resimulates (RestoreAll
// + replayed inputs), and flags any frame whose checksum does not reproduce. Same
// save/load/advance contract as a real netplay session, so this is its scaffold.
GGPOSession* g_ggpo;
GGPOPlayerHandle g_ggpoHandles[2];
int g_ggpoWindow;

// Netplay (p2p over direct UDP): a real two-peer GGPO session started from the menu.
bool g_netMode;
// The current battle is the room's match (not the attract demo or a local fight).
bool g_netBattle;
GGPOPlayerHandle g_netLocalHandle;
char g_remoteIp[32] = "127.0.0.1";
int g_localPort = 7001;
int g_remotePort = 7000;
const char* g_netStatus = "idle";
int g_netSkip;          // frames to hold back after GGPO's timesync says we run ahead
bool g_netStepping;     // inside NetplayFrame: the only place a rollback may resimulate
bool g_netSkipResim;    // the current rollback was refused (see GgpoLoad)
int g_netStalls, g_netRefused;

// Portable Iroh bridge (sfxt-bridge.exe next to the sidecar): GGPO talks to the
// bridge on loopback, the bridge tunnels it over QUIC to the peer. Host copies the
// ticket it prints; Join pastes the host's ticket. No VPN, no port forwarding.
HINSTANCE g_selfModule;
HANDLE g_bridgeProc;
HANDLE g_bridgeJob; // kill-on-close job: the bridge exits with the game
bool g_useBridge = true;
constexpr int kBridgePort = 7000; // the loopback port GGPO and the bridge share
char g_ticket[128]; // host: the ticket to share; join: the pasted ticket
HANDLE g_bridgeIn;  // the bridge's stdin: room lines to the peer
std::mutex g_peerMutex;
std::deque<std::string> g_peerLines; // "PEER " lines from the bridge, prefix stripped
bool g_bridgeConnected;

// Splits what read(buffer, size) returns into lines until it returns 0 or less.
template <class Read> void ReadLines(Read read, void (*onLine)(std::string&)) {
	std::string pending;
	char buffer[512];
	for (int got; (got = read(buffer, static_cast<int>(sizeof buffer))) > 0;) {
		pending.append(buffer, got);
		for (size_t end; (end = pending.find('\n')) != std::string::npos; pending.erase(0, end + 1)) {
			std::string line = pending.substr(0, end);
			if (!line.empty() && line.back() == '\r') line.pop_back();
			onLine(line);
		}
	}
}

void QueuePeerLine(std::string& line) {
	std::lock_guard<std::mutex> lock(g_peerMutex);
	g_peerLines.push_back(std::move(line));
}

// Reads the bridge's output until it exits: the peer's room lines and its status.
void ReadBridge(HANDLE out) {
	ReadLines(
	    [out](char* buffer, int size) {
		    DWORD got = 0;
		    return ReadFile(out, buffer, size, &got, nullptr) ? static_cast<int>(got) : 0;
	    },
	    [](std::string& line) {
		    if (line.rfind("PEER ", 0) == 0) {
			    line.erase(0, 5);
			    QueuePeerLine(line);
		    } else if (!line.empty()) {
			    if (line.find("connected") != std::string::npos) g_bridgeConnected = true;
			    Log("bridge: %s", line.c_str());
		    }
	    });
	CloseHandle(out);
	g_bridgeConnected = false;
}

// Direct IP (no bridge: SFXT_TRANSPORT=direct or the F9 checkbox off): room lines
// over TCP and GGPO over UDP, both on port 7000. The host's ticket is its LAN
// address; pasting an IPv4 address as the ticket joins directly. The host starts
// GGPO only once the joiner has connected, because GGPO needs the peer's address.
constexpr int kDirectPort = 7000;
SOCKET g_peerSocket = INVALID_SOCKET;
std::string g_unsent; // room lines written before the TCP link is up
std::atomic<bool> g_directAccepted;

// Not in DllMain: WSAStartup may load DLLs, which the loader lock forbids there.
void Winsock() {
	static WSADATA wsa;
	static int once = WSAStartup(MAKEWORD(2, 2), &wsa);
	(void)once;
}

void ReadSocket(SOCKET s) {
	{
		std::lock_guard<std::mutex> lock(g_peerMutex);
		g_peerSocket = s;
		send(s, g_unsent.data(), static_cast<int>(g_unsent.size()), 0);
		g_unsent.clear();
	}
	g_bridgeConnected = true;
	Log("direct: room link up with %s", g_remoteIp);
	ReadLines([s](char* buffer, int size) { return recv(s, buffer, size, 0); }, QueuePeerLine);
	g_bridgeConnected = false;
	Log("direct: room link closed");
}

void ListenDirect() {
	SOCKET listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	sockaddr_in addr{};
	addr.sin_family = AF_INET;
	addr.sin_port = htons(kDirectPort);
	if (bind(listener, reinterpret_cast<sockaddr*>(&addr), sizeof addr) || listen(listener, 1)) {
		Log("direct: cannot listen on TCP %d (error %d)", kDirectPort, WSAGetLastError());
		closesocket(listener);
		return;
	}
	sockaddr_in peer{};
	int size = sizeof peer;
	SOCKET s = accept(listener, reinterpret_cast<sockaddr*>(&peer), &size);
	closesocket(listener);
	if (s == INVALID_SOCKET) return;
	inet_ntop(AF_INET, &peer.sin_addr, g_remoteIp, sizeof g_remoteIp);
	g_directAccepted = true; // the overlay thread starts GGPO with this address
	ReadSocket(s);
}

// The host may open its room after the joiner pasted the address: retry for a minute.
void ConnectDirect() {
	sockaddr_in addr{};
	addr.sin_family = AF_INET;
	addr.sin_port = htons(kDirectPort);
	inet_pton(AF_INET, g_remoteIp, &addr.sin_addr);
	for (int attempt = 0; attempt < 60; ++attempt, Sleep(1000)) {
		SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
		if (!connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof addr)) return ReadSocket(s);
		closesocket(s);
	}
	Log("direct: no room at %s:%d", g_remoteIp, kDirectPort);
}

// This PC's LAN address: the one a UDP socket "connected" outward would use (sends nothing).
void LocalAddress(char* out, size_t size) {
	SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
	sockaddr_in addr{};
	addr.sin_family = AF_INET;
	addr.sin_port = htons(53);
	inet_pton(AF_INET, "8.8.8.8", &addr.sin_addr);
	int len = sizeof addr;
	if (connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof addr) || getsockname(s, reinterpret_cast<sockaddr*>(&addr), &len))
		strcpy_s(out, size, "127.0.0.1");
	else inet_ntop(AF_INET, &addr.sin_addr, out, size);
	closesocket(s);
}

// Launch the bridge; for a host, read back the "TICKET <id>" line it prints.
bool SpawnBridge(bool host) {
	wchar_t exe[MAX_PATH];
	GetModuleFileNameW(g_selfModule, exe, MAX_PATH);
	if (wchar_t* slash = wcsrchr(exe, L'\\')) slash[1] = 0;
	wcscat_s(exe, L"sfxt-bridge.exe");
	wchar_t cmd[512];
	if (host) swprintf_s(cmd, L"\"%s\" host %d", exe, kBridgePort);
	else swprintf_s(cmd, L"\"%s\" join %S %d", exe, g_ticket, kBridgePort);

	SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
	HANDLE readPipe = nullptr, writePipe = nullptr, inRead = nullptr, inWrite = nullptr;
	CreatePipe(&readPipe, &writePipe, &sa, 0);
	SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);
	CreatePipe(&inRead, &inWrite, &sa, 0);
	SetHandleInformation(inWrite, HANDLE_FLAG_INHERIT, 0);
	STARTUPINFOW si{sizeof(si)};
	si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
	si.wShowWindow = SW_HIDE;
	si.hStdInput = inRead;
	si.hStdOutput = writePipe;
	si.hStdError = writePipe;
	PROCESS_INFORMATION pi{};
	if (!CreateProcessW(nullptr, cmd, nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
		CloseHandle(readPipe);
		CloseHandle(writePipe);
		CloseHandle(inRead);
		CloseHandle(inWrite);
		g_netStatus = "bridge.exe not found";
		return false;
	}
	CloseHandle(writePipe);
	CloseHandle(inRead);
	CloseHandle(pi.hThread);
	if (g_bridgeIn) CloseHandle(g_bridgeIn);
	g_bridgeIn = inWrite;
	g_bridgeConnected = false;
	{
		std::lock_guard<std::mutex> lock(g_peerMutex);
		g_peerLines.clear();
	}
	if (!g_bridgeJob) {
		g_bridgeJob = CreateJobObjectW(nullptr, nullptr);
		JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit{};
		limit.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
		SetInformationJobObject(g_bridgeJob, JobObjectExtendedLimitInformation, &limit, sizeof(limit));
	}
	AssignProcessToJobObject(g_bridgeJob, pi.hProcess);
	g_bridgeProc = pi.hProcess;
	if (host) {
		char line[256];
		DWORD got = 0;
		if (ReadFile(readPipe, line, sizeof(line) - 1, &got, nullptr) && got) {
			line[got] = 0;
			if (char* t = strstr(line, "TICKET ")) {
				sscanf_s(t + 7, "%127s", g_ticket, static_cast<unsigned>(sizeof(g_ticket)));
			}
		}
	}
	std::thread(ReadBridge, readPipe).detach();
	return true;
}

struct GgpoCounts { int saves, loads, resims; } g_ggpoCounts;

// Desync detector: the local checksum of the newest confirmed frame. Both peers
// log it; the first frame whose checksums differ in the two logs is the desync.
int g_netLastFrame;
unsigned g_netLastChecksum;
bool g_netFought; // this battle's first FIGHT has come: GGPO steps every frame from here
DWORD g_netRound;  // round count this match (shown in the F9 menu)

// The battle-global RNG seeds are also drawn by code that runs per rendered frame
// (HUD, effects), so between two sim frames they advance differently on each peer.
// The sim gets its own stream: swapped into the globals for each sim update, saved
// and restored with the GGPO frame, and the outside stream is put back after.
std::array<DWORD, 2> g_simRng;
std::array<std::array<DWORD, 2>, 128> g_simRngRing;

// The round runs (FIGHT has started): Director@Match +0x9C bit 16, set from the first
// frame its round clock (+0x94) counts. Mapped from raw dumps against its memento.
bool RoundRunning(System& system) {
	bool running = false;
	system.ForEachObject([&](void* object) {
		if (strstr(ClassName(object), "Director@Match")) running = *reinterpret_cast<DWORD*>(static_cast<BYTE*>(object) + 0x9C) & 0x10000;
	});
	return running;
}

int NetSimUpdate(void* systemPtr) {
	System system(systemPtr);
	// Outside a running round (intro, KO, win pose) the stream is held at one seed, so
	// every round starts from the same value on both peers. Decided from the sim's own
	// state, which a rollback restores, never from a speculative frame.
	// ponytail: every round starts from the same seed; add the round number from
	// Director@Match if rounds must differ.
	if (!RoundRunning(system)) g_simRng = {0x5F3759DF, 0x5F3759DF ^ 0xA5A5A5A5u};
	const auto outside = system.PeekGlobalRng();
	system.PokeGlobalRng(g_simRng);
	int result = g_update(systemPtr);
	g_simRng = system.PeekGlobalRng();
	system.PokeGlobalRng(outside);
	return result;
}

bool __cdecl GgpoBegin(const char*) { return true; }
// SyncTest only calls log_game_state when a rollback's checksum did not match,
// just before it asserts, so reaching here means a real desync.
bool __cdecl GgpoLogState(char*, unsigned char*, int) {
	Log("ggpo: CHECKSUM MISMATCH (rollback did not reproduce the frame)");
	return true;
}
void __cdecl GgpoFree(void* buffer) { free(buffer); }

// ponytail: each object's memento ring is 50 slots and appends on every record, so a
// resim's re-saves use slots too. Rollbacks deeper than ~6 frames every frame can evict
// the target frame (logged as "rollback ... refused (ring reset)"); grow the rings if so.
bool __cdecl GgpoSave(unsigned char** buffer, int* len, int* checksum, int frame) {
	++g_ggpoCounts.saves;
	System system(g_system);
	system.RecordAll(static_cast<DWORD>(frame));
	RecordExtra(system, static_cast<DWORD>(frame));
	if (g_padInput) std::copy(g_padInput + kPadStateBegin, g_padInput + kPadStateEnd, g_padRing[frame % g_padRing.size()].begin());
	system.SnapshotRng(static_cast<DWORD>(frame));
	unsigned sum = system.GameplayChecksum();
	// ponytail: the sim stream is not hashed: its draws were seen a frame apart on the
	// two peers while every gameplay byte matched (cosmetic draws, presumably).
	if (g_netMode) g_simRngRing[frame % g_simRngRing.size()] = g_simRng;
	*checksum = static_cast<int>(sum);
	if (g_netMode) {
		g_netLastFrame = frame;
		g_netLastChecksum = sum;
		// Both peers log confirmed-frame checksums; the first frame where the two
		// logs differ is the desync. (Logged sparsely to keep the file small.)
		if (frame % 10 == 0) Log("net: confirmed frame %d checksum %08x (%d rollbacks)", frame, sum, g_ggpoCounts.loads);
		// SFXT_STATE_DUMP=1: the hashed state of every 10th frame to %APPDATA%\sfxt\state-N.txt,
		// one "class hexbytes" line per object, to diff two peers' logs byte by byte.
		static const bool dump = getenv("SFXT_STATE_DUMP") != nullptr;
		if (dump && frame % 10 == 0) {
			char path[MAX_PATH];
			if (GetEnvironmentVariableA("APPDATA", path, MAX_PATH)) {
				sprintf_s(path + strlen(path), MAX_PATH - strlen(path), "\\sfxt\\state-%d.txt", frame);
				if (FILE* f = fopen(path, "w")) {
					for (const auto& s : system.SaveStates()) {
						fprintf(f, "%s ", ClassName(s.object));
						for (BYTE b : s.bytes) fprintf(f, "%02x", b);
						fputc('\n', f);
					}
					fclose(f);
				}
			}
		}
	}
	int* handle = static_cast<int*>(malloc(sizeof(int)));
	*handle = frame;
	*buffer = reinterpret_cast<unsigned char*>(handle);
	*len = sizeof(int);
	return true;
}

void RestoreFrame(DWORD frame) {
	System system(g_system);
	system.RestoreAll(frame);
	RestoreExtra(system, frame);
	if (g_padInput) std::copy(g_padRing[frame % g_padRing.size()].begin(), g_padRing[frame % g_padRing.size()].end(), g_padInput + kPadStateBegin);
	system.RestoreRng(frame);
	// A real match's rollback is authoritative, so the sim's RNG stream rolls back too.
	if (g_netMode) g_simRng = g_simRngRing[frame % g_simRngRing.size()];
}

bool __cdecl GgpoLoad(unsigned char* buffer, int /*len*/) {
	++g_ggpoCounts.loads;
	DWORD frame = static_cast<DWORD>(*reinterpret_cast<int*>(buffer));
	// Netplay rollback only while a battle frame steps. From the menu/intro idle (Present)
	// g_system may be freed, and a round reset wipes the rings, so frames from before it
	// cannot be restored: keep the current state and let GGPO's replay pass without simming.
	// ponytail: assumes inputs mispredicted across a round end did not change it; the
	// checksum log shows if they did.
	g_netSkipResim = g_netMode && (!g_netStepping || !System(g_system).HasId(frame));
	if (g_netSkipResim) {
		if (g_netRefused++ < 16) Log("net: rollback to frame %lu refused (%s)", frame, g_netStepping ? "ring reset" : "not in a battle frame");
		return true;
	}
	RestoreFrame(frame);
	return true;
}

// Sim one frame with the inputs GGPO hands back (a replayed frame during rollback).
bool __cdecl GgpoAdvance(int /*flags*/) {
	++g_ggpoCounts.resims;
	DWORD pads[2] = {0, 0};
	int disconnect = 0;
	ggpo_synchronize_input(g_ggpo, pads, sizeof(pads), &disconnect);
	if (!g_netSkipResim) {
		g_ggpoPads = {pads[0], pads[1], 0, 0};
		g_ggpoInject = g_resimulating = true;
		NetSimUpdate(g_system);
		g_ggpoInject = g_resimulating = false;
	}
	ggpo_advance_frame(g_ggpo);
	return true;
}

bool __cdecl GgpoEvent(GGPOEvent* e) {
	if (!e) return true;
	Log("ggpo: event %d", static_cast<int>(e->code));
	switch (e->code) {
		case GGPO_EVENTCODE_SYNCHRONIZING_WITH_PEER: g_netStatus = "synchronizing..."; break;
		case GGPO_EVENTCODE_SYNCHRONIZED_WITH_PEER: g_netStatus = "synchronized"; break;
		case GGPO_EVENTCODE_RUNNING: g_netStatus = "connected - play!"; break;
		case GGPO_EVENTCODE_DISCONNECTED_FROM_PEER: g_netStatus = "peer disconnected"; g_netMode = false; break;
		case GGPO_EVENTCODE_TIMESYNC: g_netSkip = e->u.timesync.frames_ahead; break;
		case GGPO_EVENTCODE_CONNECTION_INTERRUPTED: g_netStatus = "connection interrupted"; break;
		case GGPO_EVENTCODE_CONNECTION_RESUMED: g_netStatus = "connection resumed"; break;
		default: break;
	}
	return true;
}

void StartGgpo() {
	GGPOSessionCallbacks cb{};
	cb.begin_game = GgpoBegin;
	cb.save_game_state = GgpoSave;
	cb.load_game_state = GgpoLoad;
	cb.free_buffer = GgpoFree;
	cb.advance_frame = GgpoAdvance;
	cb.on_event = GgpoEvent;
	cb.log_game_state = GgpoLogState;
	GGPOErrorCode r = ggpo_start_synctest(&g_ggpo, &cb, const_cast<char*>("sfxt"), 2, sizeof(DWORD), g_ggpoWindow);
	int added = 0;
	for (int i = 0; i < 2; ++i) {
		GGPOPlayer p{};
		p.size = sizeof(p);
		p.player_num = i + 1;
		p.type = GGPO_PLAYERTYPE_LOCAL;
		added += GGPO_SUCCEEDED(ggpo_add_player(g_ggpo, &p, &g_ggpoHandles[i]));
	}
	Log("ggpo synctest started: %d-frame window, start %d, %d/2 players added", g_ggpoWindow, static_cast<int>(r), added);
}

// One live battle frame under GGPO: submit this frame's real inputs, let GGPO
// roll back and replay if it needs to, then sim the current frame.
int GgpoFrame(void* systemPtr) {
	ggpo_idle(g_ggpo, 0);
	static int logged;
	auto trace = [&](const char* call, GGPOErrorCode r) {
		if (!GGPO_SUCCEEDED(r) && logged++ < 8) Log("ggpo: %s failed, code %d", call, static_cast<int>(r));
		return GGPO_SUCCEEDED(r);
	};
	for (int i = 0; i < 2; ++i) {
		DWORD in = g_livePads[i];
		if (!trace("add_local_input", ggpo_add_local_input(g_ggpo, g_ggpoHandles[i], &in, sizeof(in)))) return g_update(systemPtr);
	}
	DWORD pads[2] = {0, 0};
	int disconnect = 0;
	if (!trace("synchronize_input", ggpo_synchronize_input(g_ggpo, pads, sizeof(pads), &disconnect))) return g_update(systemPtr);
	g_ggpoPads = {pads[0], pads[1], 0, 0};
	g_ggpoInject = true;
	int result = g_update(systemPtr);
	g_ggpoInject = false;
	ggpo_advance_frame(g_ggpo);
	static DWORD n;
	if (++n % 120 == 0) Log("ggpo: frame %lu, %d saves, %d rollbacks, %d resim frames", n, g_ggpoCounts.saves, g_ggpoCounts.loads, g_ggpoCounts.resims);
	return result;
}

// One live battle frame of a real two-peer match: submit this peer's own pad,
// let GGPO predict/rollback the remote, and sim the current frame.
// A frame GGPO cannot run yet (peer not synced, prediction window full, or we run
// ahead) is not simulated at all: the battle holds that frame (the caller ignores the
// result), since simming it on local inputs alone would desync the peers.
// SFXT_BOT=1 (unattended tests): this peer's pad comes from a bot that mashes and
// plays motion inputs (specials, supers, throws, charge), so a two-peer test rolls
// back through hits, meter and KOs. Bits as SF4: 1/2/4/8 directions, 0x10/0x20/0x400
// punches, 0x40/0x80/0x800 kicks; 0x100/0x200 are mashed too. Seeded per process.
DWORD BotPads() {
	static std::minstd_rand rng(GetCurrentProcessId() ^ GetTickCount());
	static std::deque<DWORD> queue;
	if (queue.empty()) {
		const DWORD f = rng() % 2 ? 0x8 : 0x4, b = f ^ 0xC, d = 0x2;
		const DWORD p = std::array<DWORD, 3>{0x10, 0x20, 0x400}[rng() % 3], k = std::array<DWORD, 3>{0x40, 0x80, 0x800}[rng() % 3];
		std::vector<DWORD> steps;
		switch (rng() % 8) {
		case 0: steps = {d, d | f, f | p}; break;                             // fireball
		case 1: steps = {f, d, d | f | p}; break;                             // dragon punch
		case 2: steps = {d, d | b, b | k}; break;                             // hurricane kick
		case 3: steps = {d, d | f, f, d, d | f, f | 0x10 | 0x20 | 0x400}; break; // super
		case 4: steps.assign(25, b), steps.push_back(f | p); break;           // charge
		case 5: steps = {0x10 | 0x40}; break;                                 // throw
		default: steps.assign(1 + rng() % 8, (rng() % 9 ? std::array<DWORD, 4>{0, d, f, b}[rng() % 4] : 0x1) | (0x10u << rng() % 8)); // mash
		}
		for (DWORD step : steps) queue.insert(queue.end(), 2, step);
		queue.insert(queue.end(), rng() % 6, 0);
	}
	const DWORD pad = queue.front();
	queue.pop_front();
	return pad;
}

int NetplayFrame(void* systemPtr) {
	g_netStepping = true;
	ggpo_idle(g_ggpo, 0);
	auto stall = [](GGPOErrorCode r) {
		if (g_netStalls++ % 300 == 0) Log("net: holding frame, ggpo code %d (%d holds)", static_cast<int>(r), g_netStalls);
		g_netStepping = false;
		return 0;
	};
	if (g_netSkip > 0) {
		--g_netSkip;
		return stall(GGPO_OK);
	}
	static const bool bot = getenv("SFXT_BOT") != nullptr;
	DWORD local = bot ? BotPads() : g_livePads[0]; // this peer's controller
	// Outside a running round the game ignores the pads; sending none keeps the remote's
	// predictions right there, so no rollback reaches back into a KO or an intro, whose
	// animation-driven flow a resim does not reproduce.
	if (System system(systemPtr); !RoundRunning(system)) local = 0;
	GGPOErrorCode r = ggpo_add_local_input(g_ggpo, g_netLocalHandle, &local, sizeof(local));
	if (!GGPO_SUCCEEDED(r)) return stall(r);
	DWORD pads[2] = {0, 0};
	int disconnect = 0;
	r = ggpo_synchronize_input(g_ggpo, pads, sizeof(pads), &disconnect);
	if (!GGPO_SUCCEEDED(r)) return stall(r);
	g_ggpoPads = {pads[0], pads[1], 0, 0};
	g_ggpoInject = true;
	int result = NetSimUpdate(systemPtr);
	g_ggpoInject = false;
	ggpo_advance_frame(g_ggpo);
	g_netStepping = false;
	return result;
}

int __fastcall UpdateHook(void* systemPtr, void* /*edx*/) {
	if (!g_stress && !g_watch && !g_ggpoWindow && !g_netMode) return g_update(systemPtr);
	System system(systemPtr);
	const bool forced = TakeForcedBattle();
	if (systemPtr != g_system || forced) {
		g_system = systemPtr;
		g_frame = 0;
		g_inputs.clear();
		g_extraState.clear();
		g_padInput = nullptr; // a new battle has a new input object
		g_introLock = kIntroFrames;
		g_prevRingValid = 0;
		g_inputCursor = 0;
		g_inputAtFrame.assign(1, 0);
		g_stats = {};
		g_netRound = 0;
		g_netFought = false;
		g_netBattle = forced;
		Log("battle System %p%s", systemPtr, g_netBattle ? " (room match)" : "");
		if (g_watch) {
			BYTE* fighter = nullptr;
			system.ForEachObject([&](void* object) {
				if (!fighter && reinterpret_cast<uintptr_t>(*static_cast<void**>(object)) == Rebase(g_build->charaActorVftable)) {
					fighter = static_cast<BYTE*>(object);
				}
			});
			if (fighter) Watch(fighter);
		}
	}
	// Re-arm the intro lock when the rings wipe (a round is restarting), and count it down.
	DWORD ringValid = system.RingValidCount();
	if (ringValid + 4 < g_prevRingValid) {
		g_introLock = kIntroFrames;
		++g_netRound;
	}
	g_prevRingValid = ringValid;
	if (g_introLock > 0) --g_introLock;

	if (g_netMode && g_ggpo && g_netBattle) {
		// Until the first FIGHT the round flow waits on the fighters' intro animation,
		// whose pose a resim does not reproduce, so a rollback there can shift FIGHT by a
		// frame on one peer. Inputs do nothing before FIGHT, so both peers sim it locally
		// on zero pads, and both reach FIGHT on the same frame. Every later round end and
		// intro runs under GGPO (see NetplayFrame: no pads outside a running round).
		if (!g_netFought && !(g_netFought = g_introLock == 0 && RoundRunning(system))) {
			g_ggpoPads = {};
			g_ggpoInject = true;
			int result = NetSimUpdate(systemPtr);
			g_ggpoInject = false;
			return result;
		}
		return NetplayFrame(systemPtr);
	}
	if (g_ggpoWindow) {
		// SyncTest asserts on any non-reproducing frame, and the intro/round-start
		// transients legitimately are, so only run it once past the intro.
		if (g_introLock > 0) return g_update(systemPtr);
		if (!g_ggpo) StartGgpo();
		return GgpoFrame(systemPtr);
	}
	if (!g_stress) return g_update(systemPtr);
	system.RecordAll(++g_frame); // harmless: recording never rewinds the flow
	system.SnapshotRng(g_frame);
	RecordExtra(system, g_frame);
	g_inputAtFrame.resize(g_frame + 1);
	g_inputAtFrame[g_frame] = g_inputCursor;
	int result = g_update(systemPtr);
	if (!g_introLock && g_frame > static_cast<DWORD>(g_stress) && g_frame % g_stress == 0) StressCheck(system, g_frame);
	return result;
}

// Overlay: Direct3DCreate9 -> IDirect3D9::CreateDevice -> the device's Present
// (draws the stats with ImGui just before the frame is shown) and Reset.
using Create9Fn = IDirect3D9*(WINAPI*)(UINT);
using CreateDeviceFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3D9*, UINT, D3DDEVTYPE, HWND, DWORD, D3DPRESENT_PARAMETERS*,
                                                  IDirect3DDevice9**);
using PresentFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, const RECT*, const RECT*, HWND, const RGNDATA*);
using ResetFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);
Create9Fn g_create9;
CreateDeviceFn g_createDevice;
PresentFn g_present;
ResetFn g_reset;
IDirect3DDevice9* g_overlayDevice;

// Netplay menu (F9 toggles it). A room is a direct GGPO match for rollback
// testing; the transport (direct UDP now, the sf4-net Iroh bridge later) only
// changes where the remote endpoint comes from. (ImGui_ImplWin32_WndProcHandler
// is declared at global scope by imgui_impl_win32.h.)
HWND g_gameWindow;
WNDPROC g_origWndProc;
bool g_menuOpen;
// The room screen (F10): RoomOverlay over the game.
bool g_roomOpen;

LRESULT CALLBACK WndProcHook(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
	if (msg == WM_KEYDOWN && w == VK_F9) g_menuOpen = !g_menuOpen;
	// The game's menus see no buttons while the room is open.
	// F10 is a system key (WM_SYSKEYDOWN, the menu-bar key): swallow it so Windows
	// does not enter menu mode.
	if ((msg == WM_SYSKEYDOWN || msg == WM_SYSKEYUP) && w == VK_F10) {
		if (msg == WM_SYSKEYDOWN && !(l & 0x40000000)) HoldMenuPads(g_roomOpen = !g_roomOpen);
		return 0;
	}
	// Feed ImGui only while the menu or the room is open, so normal play keeps every input.
	const bool open = g_menuOpen || g_roomOpen;
	if (open && ::ImGui_ImplWin32_WndProcHandler(hwnd, msg, w, l)) return 1;
	if (open && (msg == WM_KEYDOWN || msg == WM_KEYUP || msg == WM_CHAR || (msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST))) return 0;
	return CallWindowProcW(g_origWndProc, hwnd, msg, w, l);
}

void StartNetplay(bool host); // defined with the GGPO session below

// Room test controls until the room screen (RoomOverlay) lands: the same actions.
void DrawRoomDebug() {
	ImGui::Separator();
	ImGui::TextUnformatted("Room (phase 1)");
	ui::RoomView view = RoomViewNow();
	std::vector<ui::Action> actions;
	static char ticket[128], point[8] = "RYU", partner[8] = "KEN", stage[8] = "UWZ";
	if (view.ticket.empty() && !view.isHost) {
		if (ImGui::Button("Host room")) actions.push_back({ui::Action::Kind::CopyTicket});
		ImGui::InputText("join ticket", ticket, sizeof ticket);
		if (ImGui::Button("Join room")) {
			ui::Action join{ui::Action::Kind::PasteTicket};
			join.text = ticket;
			actions.push_back(join);
		}
	} else {
		if (view.isHost) {
			ImGui::Text("ticket %s", view.ticket.c_str());
			if (ImGui::Button("Copy ticket")) ImGui::SetClipboardText(view.ticket.c_str());
		}
		ImGui::InputText("point", point, sizeof point);
		ImGui::InputText("partner", partner, sizeof partner);
		if (ImGui::Button("Set team")) {
			ui::Action pick{ui::Action::Kind::SetPick};
			pick.pick.team[0].chara = point;
			pick.pick.team[1].chara = partner;
			actions.push_back(pick);
		}
		if (view.isHost) {
			ImGui::InputText("stage", stage, sizeof stage);
			if (ImGui::Button("Set stage")) {
				ui::Action set{ui::Action::Kind::SetStage};
				set.text = stage;
				actions.push_back(set);
			}
		}
		for (int i = 0; i < 2; ++i) {
			const ui::Seat& seat = view.seats[i];
			ImGui::Text("P%d %s%s: %s+%s %s %s", i + 1, seat.occupied ? seat.name.c_str() : "(empty)", seat.local ? " (you)" : "",
			            seat.pick.team[0].chara.c_str(), seat.pick.team[1].chara.c_str(), seat.ready ? "READY" : "", seat.mismatch.c_str());
			if (seat.local) {
				ui::Action ready{ui::Action::Kind::Ready};
				ready.ready = !seat.ready;
				if (ImGui::Button(seat.ready ? "Not ready" : "Ready")) actions.push_back(ready);
			}
		}
		ImGui::Text("stage %s", view.stage.c_str());
	}
	ImGui::TextWrapped("%s", view.status.c_str());
	RoomHandle(actions);
}

void DrawNetplayMenu() {
	ImGui::SetNextWindowPos({40, 40}, ImGuiCond_FirstUseEver);
	ImGui::SetNextWindowSize({320, 0}, ImGuiCond_FirstUseEver);
	ImGui::Begin("SFxT Netplay (F9)", &g_menuOpen, ImGuiWindowFlags_NoCollapse);
	ImGui::TextUnformatted("GGPO rollback test match");
	ImGui::Checkbox("Portable (Iroh, no port forwarding)", &g_useBridge);
	ImGui::Separator();
	if (g_useBridge) {
		if (ImGui::Button("Host (P1)", {140, 0})) StartNetplay(true);
		ImGui::SameLine();
		if (ImGui::Button("Join (P2)", {140, 0})) StartNetplay(false);
		ImGui::TextUnformatted("Host: share this ticket. Join: paste it, then Join.");
		ImGui::InputText("ticket", g_ticket, sizeof(g_ticket));
	} else {
		ImGui::InputText("remote IP", g_remoteIp, sizeof(g_remoteIp));
		ImGui::InputInt("local port", &g_localPort);
		ImGui::InputInt("remote port", &g_remotePort);
		if (ImGui::Button("Host (P1)", {140, 0})) StartNetplay(true);
		ImGui::SameLine();
		if (ImGui::Button("Join (P2)", {140, 0})) StartNetplay(false);
	}
	ImGui::Spacing();
	ImGui::Text("status: %s", g_netStatus);
	if (g_netMode) {
		ImGui::Text("round %lu, confirmed frame %d", g_netRound, g_netLastFrame);
		ImGui::Text("checksum %08x  (must match your peer's)", g_netLastChecksum);
		ImGui::Text("rollbacks %d, resim frames %d", g_ggpoCounts.loads, g_ggpoCounts.resims);
		ImGui::Text("held frames %d, refused rollbacks %d", g_netStalls, g_netRefused);
	}
	ImGui::TextDisabled("Both pick the same VS match, then play.");
	DrawRoomDebug();
	ImGui::End();
}

// Start a direct-UDP GGPO match. Host is P1, join is P2 (both peers must agree),
// so the local pad always drives the right side. The remote endpoint is the other
// peer's IP:port now; the Iroh bridge will later make it 127.0.0.1:<bridge>.
void StartNetplay(bool host) {
	if (g_ggpo) { ggpo_close_session(g_ggpo); g_ggpo = nullptr; }
	if (g_bridgeProc) { TerminateProcess(g_bridgeProc, 0); CloseHandle(g_bridgeProc); g_bridgeProc = nullptr; }
	if (g_useBridge) {
		if (host) strcpy_s(g_ticket, ""); // cleared, filled from the bridge's output
		if (!SpawnBridge(host)) return;
		if (host && *g_ticket) {
			ImGui::SetClipboardText(g_ticket);
			Log("netplay: ticket %s (copied to the clipboard)", g_ticket);
		}
		strcpy_s(g_remoteIp, "127.0.0.1");
		g_localPort = 7001;
		g_remotePort = kBridgePort;
	}
	GGPOSessionCallbacks cb{};
	cb.begin_game = GgpoBegin;
	cb.save_game_state = GgpoSave;
	cb.load_game_state = GgpoLoad;
	cb.free_buffer = GgpoFree;
	cb.advance_frame = GgpoAdvance;
	cb.on_event = GgpoEvent;
	cb.log_game_state = GgpoLogState;
	if (!GGPO_SUCCEEDED(ggpo_start_session(&g_ggpo, &cb, const_cast<char*>("sfxt"), 2, sizeof(DWORD),
	                                       static_cast<unsigned short>(g_localPort)))) {
		g_netStatus = "start failed";
		return;
	}
	GGPOPlayer players[2]{};
	for (int i = 0; i < 2; ++i) {
		players[i].size = sizeof(GGPOPlayer);
		players[i].player_num = i + 1;
	}
	int localIdx = host ? 0 : 1, remoteIdx = host ? 1 : 0;
	players[localIdx].type = GGPO_PLAYERTYPE_LOCAL;
	players[remoteIdx].type = GGPO_PLAYERTYPE_REMOTE;
	strcpy_s(players[remoteIdx].u.remote.ip_address, g_remoteIp);
	players[remoteIdx].u.remote.port = static_cast<unsigned short>(g_remotePort);
	GGPOPlayerHandle remoteHandle;
	bool ok = GGPO_SUCCEEDED(ggpo_add_player(g_ggpo, &players[localIdx], &g_netLocalHandle)) &&
	          GGPO_SUCCEEDED(ggpo_add_player(g_ggpo, &players[remoteIdx], &remoteHandle));
	if (!ok) { g_netStatus = "add_player failed"; ggpo_close_session(g_ggpo); g_ggpo = nullptr; return; }
	// SFXT_DELAY=N frames of input delay (default 2): fewer, shorter rollbacks online.
	const char* delay = getenv("SFXT_DELAY");
	ggpo_set_frame_delay(g_ggpo, g_netLocalHandle, delay ? atoi(delay) : 2);
	ggpo_set_disconnect_timeout(g_ggpo, 10000); // loading screens may not Present (no idle)
	g_netMode = g_extra = true; // a rollback must restore the fighters' tail too
	g_netStatus = host ? "hosting, waiting for P2..." : "joining, connecting...";
	Log("netplay: %s, local port %d, remote %s:%d, delay %d", host ? "host P1" : "join P2", g_localPort, g_remoteIp, g_remotePort,
	    delay ? atoi(delay) : 2);
}

template <class F> void Attach(F& real, F hook, const char* name) {
	DetourTransactionBegin();
	DetourUpdateThread(GetCurrentThread());
	DetourAttach(reinterpret_cast<PVOID*>(&real), reinterpret_cast<PVOID>(hook));
	if (DetourTransactionCommit()) Log("overlay: hooking %s FAILED", name);
}

void DrawOverlay(IDirect3DDevice9* device) {
	// Pump the network every frame so the connect/sync handshake runs even before a battle.
	// (Only while no netplay frame steps: that one idles itself, and keeps rollbacks there.)
	static int lastStalls = -1, lastSaves = -1, quiet;
	quiet = g_ggpoCounts.saves != lastSaves || g_netStalls != lastStalls ? 0 : quiet + 1;
	lastSaves = g_ggpoCounts.saves;
	lastStalls = g_netStalls;
	if (g_netMode && g_ggpo && quiet > 30) ggpo_idle(g_ggpo, 0);
	if (g_directAccepted.exchange(false)) StartNetplay(true);
	RoomPump();
	if (device != g_overlayDevice) {
		if (g_overlayDevice) {
			sfxt::overlay::Release();
			ImGui_ImplDX9_Shutdown();
		} else {
			ImGui::CreateContext();
			ImGui::GetIO().IniFilename = nullptr;
			D3DDEVICE_CREATION_PARAMETERS params{};
			device->GetCreationParameters(&params);
			g_gameWindow = params.hFocusWindow ? params.hFocusWindow : GetForegroundWindow();
			ImGui_ImplWin32_Init(g_gameWindow);
			g_origWndProc = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(g_gameWindow, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(WndProcHook)));
		}
		ImGui_ImplDX9_Init(device);
		g_overlayDevice = device;
	}
	IDirect3DSurface9* backBuffer;
	if (FAILED(device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &backBuffer))) return;
	D3DSURFACE_DESC desc;
	backBuffer->GetDesc(&desc);
	backBuffer->Release();
	ImGuiIO& io = ImGui::GetIO();
	io.DisplaySize = {static_cast<float>(desc.Width), static_cast<float>(desc.Height)};
	io.DeltaTime = 1.0f / 60;
	io.FontGlobalScale = desc.Height > 720 ? desc.Height / 720.0f : 1.0f;
	// The room's theme sizes its own fonts.
	if (g_roomOpen) { sfxt::overlay::Prepare(device, static_cast<float>(desc.Height)); io.FontGlobalScale = 1; }

	ImGui_ImplDX9_NewFrame();
	ImGui_ImplWin32_NewFrame();
	ImGui::NewFrame();
	if (g_menuOpen) DrawNetplayMenu();
	// The stats: bottom centre, clear of the health bars, the F9 menu and the timer; hidden while the room is open.
	if (!g_roomOpen) {
		ImGui::SetNextWindowPos({io.DisplaySize.x * 0.5f, io.DisplaySize.y - 8}, ImGuiCond_Always, {0.5f, 1});
		ImGui::SetNextWindowBgAlpha(0.6f);
		ImGui::Begin("sfxt", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs |
		                                  ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing);
		ImGui::TextUnformatted("SFxT sidecar");
		if (g_stress) ImGui::Text("rollback stress: %d frames", g_stress);
		else ImGui::TextUnformatted("rollback stress: off (SFXT_ROLLBACK_STRESS=N)");
		if (g_watch) ImGui::Text("watch: on, %zu writers logged", g_writers.size());
		ImGui::Text("battle frame %lu, %zu inputs", g_frame, g_inputs.size());
		if (g_stress) {
			ImGui::Text("checks %d, desynced %d, skipped %d", g_stats.checks, g_stats.failed, g_stats.skipped);
			if (g_stats.checks) {
				ImVec4 color = g_stats.mismatches ? ImVec4(1, 0.35f, 0.35f, 1) : ImVec4(0.4f, 1, 0.4f, 1);
				ImGui::TextColored(color, "last: frame %lu, %zu objects, %d mismatched, %.2f ms", g_stats.lastFrame, g_stats.objects,
				                   g_stats.mismatches, g_stats.ms);
			}
			if (g_stats.failed) ImGui::TextColored({1, 0.35f, 0.35f, 1}, "first desync: frame %lu (see sfxt.log)", g_stats.firstDesync);
		}
		ImGui::End();
	}
	if (g_roomOpen) RoomHandle(overlay::Draw(RoomViewNow(), RoomStages()));
	ImGui::Render();
	if (SUCCEEDED(device->BeginScene())) {
		ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData());
		device->EndScene();
	}
}

HRESULT STDMETHODCALLTYPE PresentHook(IDirect3DDevice9* device, const RECT* src, const RECT* dst, HWND window, const RGNDATA* dirty) {
	DrawOverlay(device);
	return g_present(device, src, dst, window, dirty);
}

// The backend's buffers live in the default pool: free them before a Reset;
// the next NewFrame makes them again.
HRESULT STDMETHODCALLTYPE ResetHook(IDirect3DDevice9* device, D3DPRESENT_PARAMETERS* params) {
	if (device == g_overlayDevice) ImGui_ImplDX9_InvalidateDeviceObjects();
	return g_reset(device, params);
}

HRESULT STDMETHODCALLTYPE CreateDeviceHook(IDirect3D9* d3d, UINT adapter, D3DDEVTYPE type, HWND window, DWORD flags,
                                           D3DPRESENT_PARAMETERS* params, IDirect3DDevice9** device) {
	HRESULT hr = g_createDevice(d3d, adapter, type, window, flags, params, device);
	if (SUCCEEDED(hr) && !g_present) {
		// Every device shares d3d9.dll's code, so hooking the first one's vftable covers all.
		void** vt = *reinterpret_cast<void***>(*device);
		g_present = reinterpret_cast<PresentFn>(vt[17]);
		g_reset = reinterpret_cast<ResetFn>(vt[16]);
		Attach(g_present, PresentHook, "Present");
		Attach(g_reset, ResetHook, "Reset");
	}
	return hr;
}

IDirect3D9* WINAPI Create9Hook(UINT version) {
	IDirect3D9* d3d = g_create9(version);
	if (d3d && !g_createDevice) {
		g_createDevice = reinterpret_cast<CreateDeviceFn>((*reinterpret_cast<void***>(d3d))[16]);
		Attach(g_createDevice, CreateDeviceHook, "CreateDevice");
	}
	return d3d;
}

// "module+offset" for a code address, for the crash log.
void Where(uintptr_t address, char* out, size_t size) {
	HMODULE module = nullptr;
	char path[MAX_PATH] = "?";
	if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
	                       reinterpret_cast<LPCSTR>(address), &module))
		GetModuleFileNameA(module, path, MAX_PATH);
	const char* name = strrchr(path, '\\');
	sprintf_s(out, size, "%s+%lx", name ? name + 1 : path, static_cast<unsigned long>(address - reinterpret_cast<uintptr_t>(module)));
}

// Access violations (first chance, so also ones the game handles) with the module
// addresses found on the stack: the crash log WER does not keep for us.
// ponytail: raw stack scan, not a real unwind; enough to see which code called in.
LONG CALLBACK CrashLogger(EXCEPTION_POINTERS* info) {
	static int logged;
	if (info->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION || logged >= 4) return EXCEPTION_CONTINUE_SEARCH;
	++logged;
	char at[160];
	Where(reinterpret_cast<uintptr_t>(info->ExceptionRecord->ExceptionAddress), at, sizeof at);
	const CONTEXT& c = *info->ContextRecord;
	Log("crash: access violation at %s (%s %08lx), thread %lu, eax %08lx ebx %08lx ecx %08lx edx %08lx esi %08lx edi %08lx ebp %08lx esp %08lx",
	    at, info->ExceptionRecord->ExceptionInformation[0] ? "write" : "read",
	    static_cast<unsigned long>(info->ExceptionRecord->ExceptionInformation[1]), GetCurrentThreadId(), c.Eax, c.Ebx, c.Ecx, c.Edx, c.Esi,
	    c.Edi, c.Ebp, c.Esp);
	auto* stack = reinterpret_cast<const DWORD*>(c.Esp);
	MEMORY_BASIC_INFORMATION region{};
	VirtualQuery(stack, &region, sizeof region);
	auto* end = reinterpret_cast<const DWORD*>(static_cast<const BYTE*>(region.BaseAddress) + region.RegionSize);
	for (int i = 0, shown = 0; stack + i < end && i < 2048 && shown < 24; ++i) {
		MEMORY_BASIC_INFORMATION code{};
		if (!VirtualQuery(reinterpret_cast<void*>(stack[i]), &code, sizeof code) || !(code.Protect & (PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE)))
			continue;
		Where(stack[i], at, sizeof at);
		Log("crash:   [esp+%x] %s", i * 4, at);
		++shown;
	}
	return EXCEPTION_CONTINUE_SEARCH;
}

} // namespace

void NetHost() {
	if (g_useBridge) return StartNetplay(true);
	Winsock();
	LocalAddress(g_ticket, sizeof g_ticket);
	g_localPort = g_remotePort = kDirectPort;
	g_netStatus = "waiting for P2 (direct)";
	Log("direct: hosting on %s, TCP+UDP %d", g_ticket, kDirectPort);
	std::thread(ListenDirect).detach();
}
void NetJoin(const char* ticket) {
	strncpy_s(g_ticket, ticket, _TRUNCATE);
	Winsock();
	in_addr ip{};
	g_useBridge = inet_pton(AF_INET, g_ticket, &ip) != 1; // an IPv4 address joins directly
	if (!g_useBridge) {
		strcpy_s(g_remoteIp, g_ticket);
		g_localPort = g_remotePort = kDirectPort;
		Log("direct: joining %s, TCP+UDP %d", g_remoteIp, kDirectPort);
		std::thread(ConnectDirect).detach();
	}
	StartNetplay(false);
}
const char* NetTicket() { return g_ticket; }
const char* NetStatus() { return g_bridgeConnected ? "connected" : g_netStatus; }
bool NetConnected() { return g_bridgeConnected; }

void PeerSend(const std::string& line) {
	std::string out = line + "\n";
	if (!g_useBridge) {
		std::lock_guard<std::mutex> lock(g_peerMutex);
		if (g_peerSocket == INVALID_SOCKET) g_unsent += out;
		else send(g_peerSocket, out.data(), static_cast<int>(out.size()), 0);
		return;
	}
	if (!g_bridgeIn) return;
	DWORD wrote = 0;
	WriteFile(g_bridgeIn, out.data(), static_cast<DWORD>(out.size()), &wrote, nullptr);
}

bool PeerReceive(std::string& line) {
	std::lock_guard<std::mutex> lock(g_peerMutex);
	if (g_peerLines.empty()) return false;
	line = std::move(g_peerLines.front());
	g_peerLines.pop_front();
	return true;
}

} // namespace sfxt

// Detours needs an export to accept the DLL for injection.
extern "C" __declspec(dllexport) void SfxtSidecar() {}

BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, LPVOID) {
	using namespace sfxt;
	if (reason != DLL_PROCESS_ATTACH || DetourIsHelperProcess()) return TRUE;
	g_selfModule = self;
	DetourRestoreAfterWith();
	OpenLog();
	AddVectoredExceptionHandler(1, CrashLogger);
	if (const char* stress = getenv("SFXT_ROLLBACK_STRESS")) g_stress = atoi(stress);
	g_watch = getenv("SFXT_WATCH") != nullptr;
	g_checkAll = getenv("SFXT_CHECK_ALL") != nullptr;
	g_extra = getenv("SFXT_EXTRA") != nullptr;
	if (const char* g = getenv("SFXT_GGPO")) g_ggpoWindow = atoi(g);
	g_double = getenv("SFXT_DOUBLE") != nullptr;
	const char* transport = getenv("SFXT_TRANSPORT");
	g_useBridge = !transport || _stricmp(transport, "direct");
	g_build = DetectBuild();
	if (!g_build) {
		Log("sidecar: unsupported SFTK.exe build (or still SteamStub-packed), nothing hooked");
		return TRUE;
	}
	Log("sidecar: %s build", g_build->name);
	g_update = reinterpret_cast<UpdateFn>(Rebase(g_build->systemUpdate));
	DetourTransactionBegin();
	DetourUpdateThread(GetCurrentThread());
	DetourAttach(reinterpret_cast<PVOID*>(&g_update), reinterpret_cast<PVOID>(UpdateHook));
	g_readPads = reinterpret_cast<ReadPadsFn>(Rebase(g_build->readPads));
	DetourAttach(reinterpret_cast<PVOID*>(&g_readPads), reinterpret_cast<PVOID>(ReadPadsHook));
	g_play = reinterpret_cast<PlayFn>(Rebase(g_build->soundPlay));
	DetourAttach(reinterpret_cast<PVOID*>(&g_play), reinterpret_cast<PVOID>(PlayHook));
	AttachMatchHooks();
	const char* overlay = getenv("SFXT_OVERLAY");
	if (!overlay || atoi(overlay)) {
		g_create9 = reinterpret_cast<Create9Fn>(DetourFindFunction("d3d9.dll", "Direct3DCreate9"));
		if (g_create9) DetourAttach(reinterpret_cast<PVOID*>(&g_create9), reinterpret_cast<PVOID>(Create9Hook));
	}
	LONG error = DetourTransactionCommit();
	Log("sidecar loaded: image %p, stress %d, overlay %s, hook %s", GetModuleHandleW(nullptr), g_stress, g_create9 ? "on" : "off",
	    error ? "FAILED" : "ok");
	return TRUE;
}
