#include "Expiry.hxx"

#include <windows.h>
#include <winhttp.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <mutex>
#include <thread>

#include <nlohmann/json.hpp>

#include "Sfxt.hxx"
#include "Version.hxx"

#pragma comment(lib, "winhttp.lib")

namespace sfxt::expiry {
namespace {

constexpr std::uint64_t kLifetime = 7ull * 24 * 60 * 60;   // seconds a nightly plays online after its build
constexpr const wchar_t* kHost = L"ember.fraccie.be";
constexpr const wchar_t* kPath = L"/sfxt/compatibility.json";
constexpr const char* kDownload = "https://github.com/FRaccie/SFXT-Ember/releases";   // the public downloads repository

enum class State { Checking, Valid, Expired };
std::atomic<State> g_state{SFXT_EMBER_EXPIRES ? State::Checking : State::Valid};
std::mutex g_lock;
std::string g_incompatible;   // under g_lock

// Our server's answer: its time (the Date header, seconds since 1970; 0 when there is no answer), and the file when
// it was there (status 200).
struct Answer {
	std::uint64_t now = 0;
	DWORD status = 0;
	std::string body;
};

Answer Ask() {
	Answer answer;
	HINTERNET session = WinHttpOpen(L"sfxt-ember", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
	if (!session) return answer;
	WinHttpSetTimeouts(session, 5000, 5000, 5000, 5000);
	if (HINTERNET connection = WinHttpConnect(session, kHost, INTERNET_DEFAULT_HTTPS_PORT, 0)) {
		if (HINTERNET request = WinHttpOpenRequest(connection, L"GET", kPath, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)) {
			if (WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
			    WinHttpReceiveResponse(request, nullptr)) {
				SYSTEMTIME date{};
				DWORD size = sizeof date;
				if (WinHttpQueryHeaders(request, WINHTTP_QUERY_DATE | WINHTTP_QUERY_FLAG_SYSTEMTIME, WINHTTP_HEADER_NAME_BY_INDEX, &date, &size, WINHTTP_NO_HEADER_INDEX)) {
					FILETIME file;
					if (SystemTimeToFileTime(&date, &file)) {
						const std::uint64_t ticks = (static_cast<std::uint64_t>(file.dwHighDateTime) << 32) | file.dwLowDateTime;
						answer.now = ticks / 10000000ull - 11644473600ull;   // 100 ns since 1601 -> seconds since 1970
					}
				}
				size = sizeof answer.status;
				WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &answer.status, &size, WINHTTP_NO_HEADER_INDEX);
				char buffer[1024];
				DWORD read = 0;
				while (answer.body.size() < 16 * 1024 && WinHttpReadData(request, buffer, sizeof buffer, &read) && read)
					answer.body.append(buffer, read);
			}
			WinHttpCloseHandle(request);
		}
		WinHttpCloseHandle(connection);
	}
	WinHttpCloseHandle(session);
	return answer;
}

std::string Date(std::uint64_t seconds) {
	const std::time_t t = static_cast<std::time_t>(seconds);
	std::tm tm{};
	gmtime_s(&tm, &t);
	char text[32];
	std::strftime(text, sizeof text, "%Y-%m-%d", &tm);
	return text;
}

// The file: {"builds": ["sfxt-ember-1", ...], "download": "<where to get a build that works>"}. Without it (an
// older server, or not parsed) nothing is said: the rooms themselves still refuse a build they cannot serve.
void Compatibility(const Answer& answer) {
	std::string told;
	if (answer.status == 200) {
		const nlohmann::json file = nlohmann::json::parse(answer.body, nullptr, false);
		if (file.is_object() && file.contains("builds") && file["builds"].is_array()) {
			bool listed = false;
			for (const auto& build : file["builds"]) listed = listed || (build.is_string() && build.get<std::string>() == kBuild);
			const std::string download = file.contains("download") && file["download"].is_string() ? file["download"].get<std::string>() : kDownload;
			if (!listed)
				told = "This version (" SFXT_EMBER_VERSION ") no longer works with our server, so online play may fail. "
				       "Get the latest version: " + download;
			Log("compatibility: our server serves %s: %s", file["builds"].dump().c_str(), listed ? "this build is one" : "not this build");
		} else {
			Log("compatibility: our server's file did not read");
		}
	} else {
		Log("compatibility: no file on our server (%lu)", answer.status);
	}
	std::lock_guard<std::mutex> lock(g_lock);
	g_incompatible = told;
}

} // namespace

void Start() {
	std::thread([] {
		for (;;) {
			const Answer answer = Ask();
			if (!answer.now) {
				Log("expiry: our server did not answer%s", SFXT_EMBER_EXPIRES ? "; online play waits for it" : "");
				Sleep(30 * 1000);
				continue;
			}
			Compatibility(answer);
			if (SFXT_EMBER_EXPIRES) {
				const std::uint64_t end = SFXT_EMBER_BUILT_AT + kLifetime;
				g_state = answer.now < end ? State::Valid : State::Expired;
				Log("expiry: test build from %s, online until %s; our server says %s: %s", Date(SFXT_EMBER_BUILT_AT).c_str(),
				    Date(end).c_str(), Date(answer.now).c_str(), answer.now < end ? "playing" : "expired");
				if (answer.now >= end) return;
			}
			// Checked again in an hour: a game left running past the end stops too, and a server that moved on is told.
			Sleep(60 * 60 * 1000);
		}
	}).detach();
}

bool OnlineAllowed() { return g_state == State::Valid; }

std::string Reason() {
	switch (g_state.load()) {
	case State::Checking:
		return "Checking this test build with ember.fraccie.be. Online play starts when it answers.";
	case State::Expired:
		return "This test build expired on " + Date(SFXT_EMBER_BUILT_AT + kLifetime) + ". Get the latest nightly to play online.";
	default:
		return {};
	}
}

std::string Incompatible() {
	std::lock_guard<std::mutex> lock(g_lock);
	return g_incompatible;
}

} // namespace sfxt::expiry
