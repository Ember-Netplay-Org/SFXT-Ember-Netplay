#include "Reports.hxx"

#include <windows.h>

#include <mutex>
#include <set>
#include <string>

#include <sentry.h>

#include "Sfxt.hxx"

namespace sfxt::reports {
namespace {

// Bugsink (Sentry's protocol), project sfxt-ember-netplay. The key in a DSN is public: it lets a client send, nothing else.
constexpr const char* kDsn = "https://93f5a04189d041f0b712eb4ca52f9b72@bugsink.fraccie.be/3";

bool g_on;
std::mutex g_lock;
std::set<std::string> g_sent; // one report of each kind and text per run

// The folder this DLL was loaded from (the install folder: crashpad_handler.exe is there too).
std::wstring InstallDir() {
	HMODULE self = nullptr;
	GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
	                   reinterpret_cast<LPCWSTR>(&InstallDir), &self);
	wchar_t path[MAX_PATH];
	const std::wstring dll(path, GetModuleFileNameW(self, path, MAX_PATH));
	return dll.substr(0, dll.find_last_of(L'\\') + 1);
}

} // namespace

void Install(const char* release) {
	wchar_t appData[MAX_PATH];
	if (!GetEnvironmentVariableW(L"APPDATA", appData, MAX_PATH)) return;
	const std::wstring dir = std::wstring(appData) + L"\\sfxt\\"; // the log's folder (Sidecar.cxx OpenLog)
	const char* off = getenv("SFXT_REPORTS");
	if ((off && off[0] == '0') || GetFileAttributesW((dir + L"sfxt-ember-no-reports.txt").c_str()) != INVALID_FILE_ATTRIBUTES) {
		Log("reports: off (SFXT_REPORTS=0 or sfxt-ember-no-reports.txt)");
		return;
	}
	const std::wstring handler = InstallDir() + L"crashpad_handler.exe";
	if (GetFileAttributesW(handler.c_str()) == INVALID_FILE_ATTRIBUTES) {
		Log("reports: crashpad_handler.exe is not beside the sidecar; crashes are not reported");
		return;
	}
	sentry_options_t* options = sentry_options_new();
	sentry_options_set_dsn(options, kDsn);
	sentry_options_set_release(options, release);
	sentry_options_set_environment(options, "test");
	sentry_options_set_handler_pathw(options, handler.c_str());
	sentry_options_set_database_pathw(options, (dir + L"sfxt-ember-reports").c_str());
	sentry_options_add_attachmentw(options, (dir + L"sfxt.log").c_str()); // read when the report is made
	sentry_options_set_auto_session_tracking(options, 0);
	if (const char* debug = getenv("SFXT_REPORTS_DEBUG"); debug && debug[0] == '1') sentry_options_set_debug(options, 1);
	if (sentry_init(options) != 0) {
		Log("reports: the crash reporter would not start");
		return;
	}
	g_on = true;
	sentry_set_tag("game", "sfxt");
	Log("reports: crashes and problems go to Bugsink (%s)", release);
}

void Problem(const char* kind, const std::string& text) {
	if (!g_on) return;
	{
		std::lock_guard<std::mutex> lock(g_lock);
		if (!g_sent.insert(std::string(kind) + "|" + text).second || g_sent.size() > 50) return;
	}
	sentry_value_t event = sentry_value_new_message_event(SENTRY_LEVEL_WARNING, kind, text.c_str());
	sentry_value_t fingerprint = sentry_value_new_list();
	sentry_value_append(fingerprint, sentry_value_new_string(kind));
	sentry_value_set_by_key(event, "fingerprint", fingerprint);
	sentry_capture_event(event);
}

void Flush() {
	if (g_on) sentry_flush(2000);
}

} // namespace sfxt::reports
