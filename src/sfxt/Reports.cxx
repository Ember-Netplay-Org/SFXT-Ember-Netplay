#include "Reports.hxx"

#include <windows.h>

#include <share.h>
#include <cstdio>
#include <mutex>
#include <set>
#include <string>

#include <sentry.h>

#include "Hitch.hxx"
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

// Bugsink keeps no attachment of a message event or a crash, so a report carries the log in the event itself (extra.log).
// A longer log keeps its start (version, setup) and its end. Bugsink's MAX_EVENT_SIZE is 16 MiB on bugsink.fraccie.be:
// this leaves room for JSON's escapes.
constexpr size_t kLogMax = 8u << 20, kLogHead = 1u << 20;

// Bytes that are not UTF-8 (a player's name in the game's own code page) become '?': an event with them is not JSON.
void ToUtf8(std::string& s) {
	for (size_t i = 0; i < s.size();) {
		const auto c = static_cast<unsigned char>(s[i]);
		const size_t n = c < 0x80 ? 1 : (c & 0xe0) == 0xc0 ? 2 : (c & 0xf0) == 0xe0 ? 3 : (c & 0xf8) == 0xf0 ? 4 : 0;
		bool ok = n && i + n <= s.size() && (n != 2 || c >= 0xc2);
		for (size_t k = 1; ok && k < n; k++) ok = (static_cast<unsigned char>(s[i + k]) & 0xc0) == 0x80;
		if (ok) { i += n; continue; }
		s[i++] = '?';
	}
}

// The log as a report carries it: whole, or its start and end with what was left out said between them.
std::string LogText(const std::wstring& file) {
	FILE* f = _wfsopen(file.c_str(), L"rb", _SH_DENYNO); // the sidecar's own log is open for writing
	if (!f) return {};
	_fseeki64(f, 0, SEEK_END);
	const long long size = _ftelli64(f);
	std::string text;
	auto read = [&](long long at, size_t count) {
		const size_t was = text.size();
		text.resize(was + count);
		_fseeki64(f, at, SEEK_SET);
		text.resize(was + fread(&text[was], 1, count, f));
	};
	if (size <= 0) {
	} else if (static_cast<unsigned long long>(size) <= kLogMax) {
		read(0, static_cast<size_t>(size));
	} else {
		read(0, kLogHead);
		text += "\n[... " + std::to_string(size - static_cast<long long>(kLogMax)) + " bytes of the log left out ...]\n";
		read(size - static_cast<long long>(kLogMax - kLogHead), kLogMax - kLogHead);
	}
	fclose(f);
	ToUtf8(text);
	return text;
}

std::wstring g_dir; // %APPDATA%\sfxt\

void Send(const char* kind, const std::string& text, const std::wstring& log) {
	{
		std::lock_guard<std::mutex> lock(g_lock);
		if (!g_sent.insert(std::string(kind) + "|" + text).second || g_sent.size() > 50) return;
	}
	sentry_value_t event = sentry_value_new_message_event(SENTRY_LEVEL_WARNING, kind, text.c_str());
	sentry_value_t fingerprint = sentry_value_new_list();
	sentry_value_append(fingerprint, sentry_value_new_string(kind));
	sentry_value_set_by_key(event, "fingerprint", fingerprint);
	sentry_value_t extra = sentry_value_new_object();
	sentry_value_set_by_key(extra, "log", sentry_value_new_string(LogText(log).c_str()));
	sentry_value_set_by_key(event, "extra", extra);
	sentry_capture_event(event);
}

} // namespace

void Install(const char* release) {
	wchar_t appData[MAX_PATH];
	if (!GetEnvironmentVariableW(L"APPDATA", appData, MAX_PATH)) return;
	const std::wstring dir = g_dir = std::wstring(appData) + L"\\sfxt\\"; // the log's folder (Sidecar.cxx OpenLog)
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
	// A crash's own report keeps no log, so the next start sends the crashed run's log (Sidecar.cxx OpenLog keeps it as
	// sfxt.prev.log) as a report of its own: what led up to the crash, and the crash line itself.
	if (sentry_get_crashed_last_run() == 1) Send("last run crashed", "the last run crashed; this is its log", dir + L"sfxt.prev.log");
	sentry_clear_crashed_last_run();
}

// A report reads the whole log (up to kLogMax) and builds its event: on the log's thread (HITCH), once the lines
// logged before it are on disk, never on the game thread that found the problem (a desync, a room match's end).
void Problem(const char* kind, const std::string& text) {
	const hitch::Timer timer(net::FramePart::Report);
	if (g_on) PostLogJob([kind = std::string(kind), text, log = g_dir + L"sfxt.log"] { Send(kind.c_str(), text, log); });
}

void Flush() {
	if (g_on) sentry_flush(2000);
}

} // namespace sfxt::reports
