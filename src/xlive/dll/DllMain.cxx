// Ember's xlive.dll comes up in XLiveInitializeEx (5297), the game's first GFWL call: the log in <SFXT_DATA_DIR> and the
// local user's identity (BUILD_PLAN I1, I11). The sidecar is the launcher's (D24): this DLL has no import on it.
//
// Every ordinal is answered here (Exports.cxx): this DLL loads no other xlive, no compat stub and no XLiveLessNess
// (BUILD_PLAN D23, COMPAT). The game's online mode has nothing to run on: matches are offline Versus battles, and
// rooms and transport are the Ember library's (ApiNotAvailable.cxx answers what would reach one).
//
// DllMain does nothing but arm the drop-in start (DropIn.hxx: a 5-byte patch of the exe's entry point, only with an
// ember.ini beside this DLL). Teardown is left to process exit: XLiveUninitialize only logs, and the game never unloads
// xlive.dll.
#include "Api.hxx"
#include "Context.hxx"
#include "Crash.hxx"
#include "DataDir.hxx"
#include "Dll.hxx"
#include "DropIn.hxx"
#include "Identity.hxx"

#include <windows.h>

#include <mutex>
#include <string>

namespace xlive::dll {
namespace {

constexpr const wchar_t* kLogFile = L"xlive.log";
constexpr const wchar_t* kPrevLogFile = L"xlive.prev.log";   // the last run's, for the sidecar's crash report (CR)

void OpenLog(Log& log) {
	const std::wstring dir = DataDirFromEnvironment();   // I11, the sidecar's and the launcher's rule
	if (dir.empty()) return;
	const std::wstring path = DataFile(dir, kLogFile);
	// The last run's survives a relaunch after a crash, as sfxt.prev.log does (the next start reports it with the crash);
	// not while another instance writes it (it opens the log shared for deleting, so a plain rename would take it away).
	const HANDLE last = CreateFileW(path.c_str(), GENERIC_READ | DELETE, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
		FILE_ATTRIBUTE_NORMAL, nullptr);
	if (last != INVALID_HANDLE_VALUE) {
		CloseHandle(last);
		MoveFileExW(path.c_str(), DataFile(dir, kPrevLogFile).c_str(), MOVEFILE_REPLACE_EXISTING);
	}
	// One run per file, as sfxt.log: the log appends, so start it empty. Another instance that has it open keeps it.
	const HANDLE fresh = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
		FILE_ATTRIBUTE_NORMAL, nullptr);
	if (fresh != INVALID_HANDLE_VALUE) CloseHandle(fresh);
	log.OpenFile(path);
}

void Start() {
	Context& context = Context::Process();
	OpenLog(context.log);
	dropin::FlushTo(context.log);   // what the drop-in start did before there was a log (DropIn.hxx)
	context.id = IdentityFromSettings();
	context.log.Printf("ordinals: all 114 Ember's own (offline: no network, no LIVE)");
	context.log.Printf("signed in locally as %s (xuid 0x%016llx)", context.id.name.c_str(), context.id.xuid);
}

std::once_flag g_started;

volatile LONG g_misuseBound;

} // namespace

void BindMisuseSink() {
	if (g_misuseBound) return;
	for (const wchar_t* name : {L"SfxtSidecar.run.dll", L"SfxtSidecar.dll"}) {
		const HMODULE sidecar = GetModuleHandleW(name);
		const auto sink = sidecar ? reinterpret_cast<crash::Misuse::Sink>(GetProcAddress(sidecar, "SfxtReportProblem")) : nullptr;
		if (!sink) continue;
		crash::Misuse::Process().SetSink(sink);
		InterlockedExchange(&g_misuseBound, 1);
		return;
	}
}

} // namespace xlive::dll

namespace xlive::api {

// The game calls it once; a second call finds everything up and only logs.
HRESULT XLiveInitializeEx(XLIVE_INITIALIZE_INFO*, DWORD) {
	std::call_once(dll::g_started, dll::Start);
	Context::Process().log.Printf("XLiveInitializeEx -> 0");
	return S_OK;
}

} // namespace xlive::api

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID) {
	if (reason != DLL_PROCESS_ATTACH) return TRUE;
	DisableThreadLibraryCalls(instance);
	xlive::dropin::Arm(instance);   // ember.ini beside this DLL: the exe's entry point brings the sidecar up (DropIn.hxx)
	return TRUE;
}
