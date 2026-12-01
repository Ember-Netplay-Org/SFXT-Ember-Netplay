// Crash and problem reports to Bugsink (bugsink.fraccie.be), with Sentry's native SDK (package CR).
//   - A crash (an exception nothing handles, in the game, the sidecar, xlive.dll or GGPO) is caught by
//     crashpad_handler.exe beside the sidecar, which writes a minidump and sends it; crashpad_wer.dll beside it takes
//     the fast-fail ones Windows ends without an exception handler. Bugsink keeps no log of a crash, so the next start
//     sends the crashed run's logs (sfxt.prev.log, xlive.prev.log) as a report of its own, with the crashed run's id.
//   - What ends the process without an exception (a pure virtual call, abort or std::terminate, GGPO's assertion), what
//     the CRT would end it for (an invalid parameter), out of memory and the hang watchdog: a minidump of this process
//     written here (xlive/core/CrashDump.hxx) and sent with the logs.
//   - Problems the game gets through (a desync, xlive API misuse, a room match that did not start, the bridge's panic
//     or exit) as warnings, once each per run, with the logs; a desync carries this side's DESYNC block for
//     scripts/desync-diff.ps1.
//   - Dumps others wrote (the launcher's crash, the bridge's panic) wait in <data dir>\reports\pending; the next start
//     sends them.
// Every report carries the version, the commit, the game exe's hash and build, the lobby entry (hooks|flow), the room
// size, and the tails of sfxt.log, xlive.log, the bridge's output and the launcher's log.
// Off with SFXT_REPORTS=0 or a file sfxt-ember-no-reports.txt in the data dir or %APPDATA%\sfxt. SFXT_REPORTS_DSN sends
// them elsewhere (the tests' local sink). SFXT_CRASH_TEST=<kind> makes one of each (SelfTest; I11).
#pragma once
#include <windows.h>

#include <string>

namespace sfxt::reports {

// DllMain, before any thread of the sidecar runs: the CRT's handlers (pure virtual call, invalid parameter, SIGABRT,
// operator new), the out-of-memory reserve and dbghelp. Attach also hooks SetUnhandledExceptionFilter (the game's own
// filter would take crashes from crashpad) and GetProcAddress (an ordinal xlive.dll does not export); call it inside
// the sidecar's Detours transaction.
void InstallHandlers();
void AttachHooks();
void Install(const char* release); // its own thread, once DllMain has returned
void Problem(const char* kind, const std::string& text);
void Flush(); // waits up to 2 s for reports in flight, before the process exits

// A problem that ends the process next, with a minidump at the caller (or at `exception`) under `code`
// (CrashDump.hxx). Synchronous: the report is sent (up to 5 s) before it returns. Once per process.
// threadId: the thread `exception` is of, when it is not the caller's.
void Fatal(const char* kind, const std::string& text, unsigned long code, EXCEPTION_POINTERS* exception = nullptr, unsigned long threadId = 0);
// The hang watchdog (its own thread): the game thread `threadId` stuck at `at` with the registers it had. At most
// three dumps per run.
void Hang(DWORD threadId, const CONTEXT& context, const std::string& at);
// A pure virtual call in the game's own code (its CRT's handler, which the sidecar points here; `at` its caller).
void GamePureCall(const std::string& at);
// GGPO's assertion (its ASSERT exits the process with no exception): logged, the log flushed, the report sent.
void GgpoAssertion(const char* message);
// A desync this side found: battle and frame, and the DESYNC block it logged (its inputs and state lines). The block
// (up to 6 MB) is taken by value: the caller moves it in, and it is moved on into the report, never copied.
void Desync(int battle, int frame, std::string block);

// The report's context, from any thread (applied off the game thread): a tag every later report carries (crashes
// too). Room size and lobby entry are set where the sidecar knows them.
void SetTag(const char* key, const std::string& value);
void SetRoomSize(int members);

// The bridge's output, line by line (its tail goes in every report), and its end: a PANIC line from its panic hook
// (rust/sfxt-bridge/src/panic.rs) sends its dump; a non-zero exit that was not asked for (expected false) is reported.
void BridgeLine(const std::string& line);
void BridgeExited(unsigned long code, bool expected);

// SFXT_CRASH_TEST=<kind> (I11), run on the reports thread after Install: each kind makes its report through the path
// the real problem takes, then ends the process. False when the variable is unset.
bool SelfTest();
bool SelfTesting();

} // namespace sfxt::reports

// For xlive.dll (found by name, no import: D24): a problem it found, reported as Problem does.
extern "C" __declspec(dllexport) void __cdecl SfxtReportProblem(const char* kind, const char* text);
