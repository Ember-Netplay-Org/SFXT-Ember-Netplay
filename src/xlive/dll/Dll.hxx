// What the parts of xlive.dll tell each other: DllMain.cxx brings the process's xlive up in XLiveInitializeEx, and
// Exports.cxx is the game's ordinal table.
#pragma once

namespace xlive::dll {

// CR: points the misuse reports (Crash.hxx) at the sidecar's SfxtReportProblem export, found by name in the process
// (SfxtSidecar.run.dll as the launcher injects it, or SfxtSidecar.dll) the first time it is there; no import on the
// sidecar (D24). Without a sidecar the misuse stays in xlive.log.
void BindMisuseSink();

} // namespace xlive::dll
