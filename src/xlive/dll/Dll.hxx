// What the three parts of xlive.dll tell each other: DllMain.cxx brings the process's xlive up in XLiveInitializeEx,
// Exports.cxx is the game's ordinal table, EmberNet.cxx answers the sidecar (BUILD_PLAN §2 I6).
#pragma once

#include "ITransport.hxx"

#include <windows.h>

namespace xlive::dll {


// CR: points the misuse reports (Crash.hxx) at the sidecar's SfxtReportProblem export, found by name in the process
// (SfxtSidecar.run.dll as the launcher injects it, or SfxtSidecar.dll) the first time it is there; no import on the
// sidecar (D24). Without a sidecar the misuse stays in xlive.log.
void BindMisuseSink();

// EmberNet's view of the room's lines: the I2 LINE frames this xlive received, until the sidecar polls them. Listens on
// the process Context from XLiveInitializeEx on.
ITransportListener& LineInbox();

// NAME (EmberNet_SetName): the player's new name for the game's sign-in answers and the next room's HELLO, cleaned as
// I1 says. 1 = the name now, 0 = SFXT_NAME holds it, -1 = before XLiveInitializeEx.
int RenameSelf(const char* name);

} // namespace xlive::dll
