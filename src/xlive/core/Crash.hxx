// xlive API misuse the game triggers (package CR): an export answered with an invalid-argument result (a null out
// pointer, an index past the table, a flag Ember does not take), or an ordinal the game looks up that xlive.dll does
// not export (the sidecar sees that one: its GetProcAddress hook). Each is logged once per export in xlive.log,
//   [<ms>] xlive: misuse <Name> (ordinal <n>) -> 0x<result>
// and handed to the sink (xlive.dll binds it to the sidecar's report, SfxtReportProblem), once per export and run.
// Plain: the unit tests drive it with a Log sink.
#pragma once

#include "Log.hxx"

#include <cstdint>
#include <mutex>
#include <set>
#include <string>

namespace xlive::crash {

// The results that say the caller passed what the export does not take: Win32 ERROR_INVALID_PARAMETER (87), and the
// HRESULTs E_INVALIDARG, E_POINTER and HRESULT_FROM_WIN32(87). Not ERROR_INVALID_HANDLE: a closed handle is answered
// that way on purpose (Handles.hxx), and the compat stub's handles pass through it.
bool IsMisuse(uint32_t result);

// The text a misuse report carries: "<Name> (ordinal <n>) -> 0x<result>".
std::string MisuseText(const char* name, int ordinal, uint32_t result);

class Misuse {
public:
	using Sink = void (*)(const char* kind, const char* text);

	// Where a first misuse of an export goes besides the log (the sidecar's report); null keeps it in the log.
	void SetSink(Sink sink);
	// One call's result: a misuse is logged (log may be null) and sunk the first time for its export. True if it was a
	// misuse.
	bool Check(Log* log, const char* name, int ordinal, uint32_t result);
	// The exports reported so far.
	size_t Reported() const;

	// The process's (xlive.dll's thunks).
	static Misuse& Process();

private:
	mutable std::mutex lock_;
	std::set<int> reported_;
	Sink sink_ = nullptr;
};

} // namespace xlive::crash
