// Crash and problem reports to Bugsink (bugsink.fraccie.be), with Sentry's native SDK: a crash is caught by
// crashpad_handler.exe (beside the sidecar), which writes a minidump and sends it with sfxt.log; problems the game
// gets through (a rollback that did not reproduce) are sent as warnings, once each per run.
// Off with SFXT_REPORTS=0 or a file sfxt-ember-no-reports.txt in %APPDATA%\sfxt.
#pragma once
#include <string>

namespace sfxt::reports {

void Install(const char* release);   // first frame
void Problem(const char* kind, const std::string& text);
void Flush(); // waits up to 2 s for reports in flight, before the process exits

} // namespace sfxt::reports
