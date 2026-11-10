// What the three parts of xlive.dll tell each other: DllMain.cxx brings the process's xlive up in XLiveInitializeEx,
// Exports.cxx is the game's ordinal table, EmberNet.cxx answers the sidecar (BUILD_PLAN §2 I6).
#pragma once

#include "ITransport.hxx"

#include <windows.h>

namespace xlive::dll {

// The compat stub's XCloseHandle and XEnumerate, for the handles that are not Ember's (Handles.hxx). Loads
// sfxt_xlive_compat.dll once, with the loader's search order, the first time it is called: from XLiveInitializeEx
// or from the first XCloseHandle/XEnumerate, never from DllMain (the loader lock).
void LoadCompatRoutes();

// CR: points the misuse reports (Crash.hxx) at the sidecar's SfxtReportProblem export, found by name in the process
// (SfxtSidecar.run.dll as the launcher injects it, or SfxtSidecar.dll) the first time it is there; no import on the
// sidecar (D24). Without a sidecar the misuse stays in xlive.log.
void BindMisuseSink();

// EmberNet's view of the room's lines: the I2 LINE frames this xlive received, until the sidecar polls them. Listens on
// the process Context from XLiveInitializeEx on.
ITransportListener& LineInbox();

} // namespace xlive::dll
