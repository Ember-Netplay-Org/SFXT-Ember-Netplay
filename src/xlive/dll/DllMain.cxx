// Ember's xlive.dll comes up in XLiveInitializeEx (5297), the game's first GFWL call: the log in <SFXT_DATA_DIR>,
// the Context from the environment (BUILD_PLAN I1, I11), XC1's and XC2's modules, and the link to the bridge or hub
// (LinkTransport on 127.0.0.1:L). The sidecar is the launcher's (D24): this DLL has no import on it.
//
// DllMain does nothing but arm the drop-in start (DropIn.hxx: a 5-byte patch of the exe's entry point, only with an
// ember.ini beside this DLL). Bring-up starts a thread and loads the compat stub, neither of which is allowed under the
// loader lock, and teardown is left to process exit: XLiveUninitialize is the compat stub's (forwarded), the game
// never unloads xlive.dll, and joining the link's thread from DLL_PROCESS_DETACH would deadlock on the loader lock.
#include "Api.hxx"
#include "Content.hxx"
#include "Context.hxx"
#include "Crash.hxx"
#include "DataDir.hxx"
#include "Dll.hxx"
#include "DropIn.hxx"
#include "Handles.hxx"
#include "Identity.hxx"
#include "LinkTransport.hxx"

#include <windows.h>

#include <cwchar>
#include <memory>
#include <mutex>
#include <string>

namespace xlive::dll {
namespace {

constexpr const wchar_t* kCompatDll = L"sfxt_xlive_compat.dll";
constexpr const wchar_t* kLogFile = L"xlive.log";
constexpr const wchar_t* kPrevLogFile = L"xlive.prev.log";   // the last run's, for the sidecar's crash report (CR)
constexpr WORD kCompatXCloseHandle = 5251;
constexpr WORD kCompatXEnumerate = 5256;
constexpr WORD kCompatPBufferSetDword = 5021;   // the licence buffer the game allocates with the compat stub's 5016

// The process's xlive, from XLiveInitializeEx to process exit.
struct Runtime {
	Context context;
	std::unique_ptr<LinkTransport> link;
};

Runtime* g_runtime = nullptr;

std::wstring Environment(const wchar_t* name) {
	wchar_t value[MAX_PATH];
	const DWORD n = GetEnvironmentVariableW(name, value, MAX_PATH);
	return n && n < MAX_PATH ? std::wstring(value, n) : std::wstring();
}

// SFXT_SEAT (hub only, I11): a seat 0..5, else any.
uint8_t RequestedSeat() {
	const std::wstring text = Environment(L"SFXT_SEAT");
	if (text.size() != 1 || text[0] < L'0' || text[0] >= L'0' + kMaxMembers) return link::kAnySeat;
	return static_cast<uint8_t>(text[0] - L'0');
}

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
	auto* runtime = new Runtime;   // never freed: see the top of the file
	Context& context = runtime->context;
	OpenLog(context.log);
	dropin::FlushTo(context.log);   // what the drop-in start did before there was a log (DropIn.hxx)
	context.id = IdentityFromEnvironment();
	context.settings.portBase = PortBaseFromEnvironment(&context.log);
	context.settings.requestedSeat = RequestedSeat();
	LinkOptions options;
	options.linkPort = LinkPortFromEnvironment(&context.log);
	options.log = &context.log;
	runtime->link = std::make_unique<LinkTransport>(options);
	CreateSessionModule(context);
	CreateSocketModule(context);
	context.AddListener(&LineInbox());
	Context::SetProcess(&context);
	g_runtime = runtime;
	LoadCompatRoutes();
	context.log.Printf("link to 127.0.0.1:%u as %s (xuid 0x%016llx, base %u)", options.linkPort, context.id.name.c_str(),
		context.id.xuid, context.settings.portBase);
	context.Start(*runtime->link);
}

std::once_flag g_started;
std::once_flag g_compatLoaded;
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

void LoadCompatRoutes() {
	std::call_once(g_compatLoaded, [] {
		const HMODULE compat = LoadLibraryW(kCompatDll);
		Context* context = Context::Current();
		if (!compat) {
			if (context) context->log.Printf("compat sfxt_xlive_compat.dll missing (error %lu)", GetLastError());
			return;
		}
		CompatRoutes routes;
		routes.closeHandle = reinterpret_cast<decltype(routes.closeHandle)>(
			GetProcAddress(compat, MAKEINTRESOURCEA(kCompatXCloseHandle)));
		routes.enumerate = reinterpret_cast<decltype(routes.enumerate)>(
			GetProcAddress(compat, MAKEINTRESOURCEA(kCompatXEnumerate)));
		SetCompatRoutes(routes);
		const auto setDword = reinterpret_cast<PBufferSetDwordFn>(GetProcAddress(compat, MAKEINTRESOURCEA(kCompatPBufferSetDword)));
		ContentStore::Process().SetPBufferWriter(setDword);
		if (context) {
			context->log.Printf("compat sfxt_xlive_compat.dll close %d enumerate %d pbuffer %d", routes.closeHandle ? 1 : 0,
				routes.enumerate ? 1 : 0, setDword ? 1 : 0);
		}
	});
}

} // namespace xlive::dll

namespace xlive::api {

// The game calls it once; a second call finds everything up and only logs.
HRESULT XLiveInitializeEx(XLIVE_INITIALIZE_INFO* pXii, DWORD dwTitleXLiveVersion) {
	(void)pXii;
	(void)dwTitleXLiveVersion;
	std::call_once(dll::g_started, dll::Start);
	dll::g_runtime->context.log.Printf("XLiveInitializeEx -> 0");
	return S_OK;
}

} // namespace xlive::api

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID) {
	if (reason != DLL_PROCESS_ATTACH) return TRUE;
	DisableThreadLibraryCalls(instance);
	xlive::dropin::Arm(instance);   // ember.ini beside this DLL: the exe's entry point brings the sidecar up (DropIn.hxx)
	return TRUE;
}
