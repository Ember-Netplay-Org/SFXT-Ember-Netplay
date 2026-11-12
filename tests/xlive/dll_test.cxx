// SfxtXliveDll: the built xlive.dll as the game and the sidecar meet it, on a mock bridge (BUILD_PLAN §3 XD).
//   - before XLiveInitializeEx: EmberNet answers an empty room, and nobody is signed in;
//   - 5297 opens <SFXT_DATA_DIR>\xlive.log, builds the identity and settings from the environment (I1, I11) and links
//     to 127.0.0.1:SFXT_LINK_PORT with that HELLO;
//   - EmberNet (I6): Self and Members follow SEAT and MEMBER, lines go both ways, SessionStarts counts XSessionStart;
//   - Ember answers every ordinal itself: foreign handles are refused (5251) or empty (5256), and no compat stub is
//     loaded even with one on the DLL search path (BUILD_PLAN D23).
#include "LinkProtocol.hxx"
#include "Members.hxx"
#include "XliveTypes.hxx"
#include "mock_bridge.hxx"
#include "test_support.hxx"

#include "EmberNet.h"

#include <windows.h>

#include <chrono>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>

namespace {

using namespace xlive;

constexpr uint16_t kPortBase = 17300;
constexpr uint8_t kSeat = 2;
constexpr uint8_t kGen = 1;
constexpr uint8_t kOtherSeat = 0;
constexpr uint32_t kWaitMs = 5000;

template <typename Fn>
Fn Ordinal(HMODULE module, unsigned ordinal) {
	auto f = reinterpret_cast<Fn>(GetProcAddress(module, MAKEINTRESOURCEA(ordinal)));
	CHECK(f != nullptr);
	return f;
}

template <typename Fn>
Fn Named(HMODULE module, const char* name) {
	auto f = reinterpret_cast<Fn>(GetProcAddress(module, name));
	CHECK(f != nullptr);
	return f;
}

template <typename Predicate>
bool Eventually(Predicate predicate) {
	for (auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(kWaitMs);
		 std::chrono::steady_clock::now() < end;) {
		if (predicate()) return true;
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	return predicate();
}

std::wstring TempFolder() {
	wchar_t temp[MAX_PATH];
	GetTempPathW(MAX_PATH, temp);
	// A folder SFXT_DATA_DIR names may not exist yet (an e2e run's): xlive.dll makes it, two levels deep here.
	return std::wstring(temp) + L"sfxt-xlive-dll-" + std::to_wstring(GetCurrentProcessId()) + L"\\data";
}

std::string ReadAll(const std::wstring& path) {
	std::ifstream file(path, std::ios::binary);
	std::stringstream text;
	text << file.rdbuf();
	return text.str();
}

link::Member MemberFrame(uint8_t seat, uint64_t xuid, const char* name, const link::RoomNonce& nonce) {
	link::Member m;
	m.seat = seat;
	m.gen = kGen;
	m.up = true;
	m.ina = MemberInAddr(seat, kGen);
	m.xnaddr = MemberXnAddr(seat, kGen, nonce);
	m.xuid = xuid;
	m.rttMs = 12;
	m.name = name;
	return m;
}

} // namespace

int main() {
	mock::MockBridge bridge;
	const std::wstring data = TempFolder();
	SetEnvironmentVariableW(L"SFXT_DATA_DIR", data.c_str());
	SetEnvironmentVariableW(L"SFXT_LINK_PORT", std::to_wstring(bridge.port()).c_str());
	SetEnvironmentVariableW(L"SFXT_BRIDGE_PORT", std::to_wstring(kPortBase).c_str());
	SetEnvironmentVariableW(L"SFXT_INSTANCE", L"3");
	SetEnvironmentVariableW(L"SFXT_NAME", L"Probe");
	SetEnvironmentVariableW(L"SFXT_SEAT", L"2");
	SetEnvironmentVariableW(L"SFXT_XUID", nullptr);
	// A stray sfxt_xlive_compat.dll on the search path: Ember's xlive.dll must not load it.
	CHECK(SetDllDirectoryW(L"" SFXT_PROBE_COMPAT_DIR));

	HMODULE xlive = LoadLibraryW(L"" SFXT_XLIVE_DLL);
	CHECK(xlive != nullptr);
	auto version = Named<EmberNet_VersionFn>(xlive, "EmberNet_Version");
	auto self = Named<EmberNet_SelfFn>(xlive, "EmberNet_Self");
	auto members = Named<EmberNet_MembersFn>(xlive, "EmberNet_Members");
	auto sendLine = Named<EmberNet_SendLineFn>(xlive, "EmberNet_SendLine");
	auto pollLine = Named<EmberNet_PollLineFn>(xlive, "EmberNet_PollLine");
	auto portBase = Named<EmberNet_PortBaseFn>(xlive, "EmberNet_PortBase");
	auto sessionStarts = Named<EmberNet_SessionStartsFn>(xlive, "EmberNet_SessionStarts");
	auto initialize = Ordinal<HRESULT(__stdcall*)(void*, DWORD)>(xlive, 5297);
	auto signinState = Ordinal<DWORD(__stdcall*)(DWORD)>(xlive, 5262);
	auto closeHandle = Ordinal<BOOL(__stdcall*)(HANDLE)>(xlive, 5251);
	auto enumerate = Ordinal<DWORD(__stdcall*)(HANDLE, void*, DWORD, DWORD*, void*)>(xlive, 5256);
	auto sessionCreate = Ordinal<DWORD(__stdcall*)(DWORD, DWORD, DWORD, DWORD, ULONGLONG*, XSESSION_INFO*, void*,
		HANDLE*)>(xlive, 5300);
	auto sessionStart = Ordinal<DWORD(__stdcall*)(HANDLE, DWORD, void*)>(xlive, 5318);
	auto sessionDelete = Ordinal<DWORD(__stdcall*)(HANDLE, void*)>(xlive, 5330);

	// Before XLiveInitializeEx: an empty room, B from the environment, nobody signed in.
	EmberNetMember one{};
	EmberNetMember all[6] = {};
	int from = -1;
	char text[64] = {};
	CHECK_EQ(version(), EMBERNET_VERSION);
	CHECK_EQ(self(&one), 0);
	CHECK_EQ(members(all, 6), 0);
	CHECK_EQ(sendLine(-1, "early"), -1);
	CHECK_EQ(pollLine(&from, text, sizeof text), 0);
	CHECK_EQ(portBase(), int{kPortBase});
	CHECK_EQ(sessionStarts(), 0);
	CHECK_EQ(signinState(0), DWORD{0});

	CHECK_EQ(initialize(nullptr, 0x00030000), S_OK);
	CHECK_EQ(initialize(nullptr, 0x00030000), S_OK);   // a second call only logs
	CHECK(bridge.WaitFrames(0, 1, kWaitMs));
	CHECK_EQ(bridge.clients(), size_t{1});
	const auto first = bridge.Frames(0);   // a copy: the pointer below points into it
	const auto* hello = std::get_if<link::Hello>(&first[0]);
	CHECK(hello != nullptr);
	CHECK_EQ(hello->pid, GetCurrentProcessId());
	CHECK_EQ(hello->requestedSeat, kSeat);
	CHECK_EQ(hello->portBase, kPortBase);
	CHECK_EQ(hello->xuid, 0x00090000E2E00003ull);
	CHECK_EQ(hello->name, std::string("Probe"));
	CHECK_EQ(signinState(0), kSigninToLive);

	// SEAT and the room's MEMBERs: EmberNet sees self and the others by seat.
	link::Seat seat;
	seat.seat = kSeat;
	seat.gen = kGen;
	seat.ina = MemberInAddr(kSeat, kGen);
	for (size_t i = 0; i < seat.roomNonce.size(); ++i) seat.roomNonce[i] = static_cast<uint8_t>(0xA0 + i);
	seat.xnaddr = MemberXnAddr(kSeat, kGen, seat.roomNonce);
	CHECK(bridge.Send(0, link::Frame{seat}));
	CHECK(bridge.Send(0, link::Frame{MemberFrame(kOtherSeat, 0x00090000E2E00001ull, "Host", seat.roomNonce)}));
	CHECK(bridge.Send(0, link::Frame{MemberFrame(kSeat, 0x00090000E2E00003ull, "Probe", seat.roomNonce)}));
	CHECK(Eventually([&] { return self(&one) == 1 && members(all, 6) == 2; }));
	CHECK_EQ(one.seat, int{kSeat});
	CHECK_EQ(one.gen, int{kGen});
	IN_ADDR ina = MemberInAddr(kSeat, kGen);
	CHECK(std::memcmp(&one.ina, &ina, sizeof ina) == 0);
	CHECK_EQ(members(all, 6), 2);
	CHECK_EQ(all[0].seat, int{kOtherSeat});
	CHECK_EQ(std::string(all[0].name), std::string("Host"));
	CHECK_EQ(all[0].rttMs, 12);
	CHECK_EQ(all[1].seat, int{kSeat});
	CHECK_EQ(members(all, 1), 1);   // as many as fit

	// Lines: in, in order, cut to the caller's buffer; out, to everyone or one seat.
	CHECK(bridge.Send(0, link::Frame{link::Line{kOtherSeat, "bslots 1 1"}}));
	CHECK(bridge.Send(0, link::Frame{link::Line{kOtherSeat, "a line longer than eight"}}));
	CHECK(Eventually([&] { return pollLine(&from, text, sizeof text) == 1; }));
	CHECK_EQ(from, int{kOtherSeat});
	CHECK_EQ(std::string(text), std::string("bslots 1 1"));
	CHECK(Eventually([&] { return pollLine(&from, text, 8) == 1; }));
	CHECK_EQ(std::string(text), std::string("a line "));
	CHECK_EQ(pollLine(&from, text, sizeof text), 0);
	const size_t before = bridge.Frames(0).size();
	CHECK_EQ(sendLine(-1, "sum 0.1 600 1234"), 0);
	CHECK_EQ(sendLine(kOtherSeat, "bend 1"), 0);
	CHECK_EQ(sendLine(6, "nobody"), -1);
	CHECK_EQ(sendLine(-2, "nobody"), -1);
	CHECK(bridge.WaitFrames(0, before + 2, kWaitMs));
	const auto frames = bridge.Frames(0);
	const auto* toAll = std::get_if<link::Line>(&frames[before]);
	const auto* toOne = std::get_if<link::Line>(&frames[before + 1]);
	CHECK(toAll && toOne);
	CHECK_EQ(toAll->seat, link::kAllOthers);
	CHECK_EQ(toAll->text, std::string("sum 0.1 600 1234"));
	CHECK_EQ(toOne->seat, kOtherSeat);

	// SessionStarts: the XSessionStart calls on the session XSessionCreate handed out last.
	ULONGLONG nonce = 0;
	XSESSION_INFO info{};
	HANDLE session = nullptr;
	CHECK_EQ(sessionCreate(0x2F, 0, 5, 1, &nonce, &info, nullptr, &session), DWORD{ERROR_SUCCESS});
	CHECK(session != nullptr);
	CHECK_EQ(sessionStarts(), 0);
	CHECK_EQ(sessionStart(session, 0, nullptr), DWORD{ERROR_SUCCESS});
	CHECK_EQ(sessionStart(session, 0, nullptr), DWORD{ERROR_SUCCESS});
	CHECK_EQ(sessionStarts(), 2);
	CHECK_EQ(sessionDelete(session, nullptr), DWORD{ERROR_SUCCESS});
	CHECK_EQ(sessionStarts(), 0);
	CHECK(closeHandle(session));

	// Handles that are not Ember's: refused, and enumerated as empty (an offline enumerator's -1, §10b).
	CHECK(!closeHandle(reinterpret_cast<HANDLE>(0x1234)));
	CHECK(!closeHandle(INVALID_HANDLE_VALUE));
	DWORD items = 5;
	CHECK_EQ(enumerate(INVALID_HANDLE_VALUE, nullptr, 0, &items, nullptr), DWORD{ERROR_NO_MORE_FILES});
	CHECK_EQ(items, DWORD{0});
	CHECK(GetModuleHandleW(L"sfxt_xlive_compat.dll") == nullptr);

	const std::string log = ReadAll(data + L"\\xlive.log");
	CHECK(log.find("xlive: XLiveInitializeEx -> 0") != std::string::npos);
	CHECK(log.find("xlive: XUserGetSigninState 0 -> 2") != std::string::npos);
	CHECK(log.find("xlive: link seat 2 1") != std::string::npos);
	CHECK(log.find("xlive: ordinals: all 114 Ember's own (no compat stub, no XLiveLessNess)") != std::string::npos);
	CHECK(log.find("compat sfxt_xlive_compat.dll") == std::string::npos);
	std::puts("SfxtXliveDll: ok");
	// xlive.dll stays loaded with its link running, as in the game: the process ends it.
	return 0;
}
