// The one xlive of the process: its identity, log and notification listeners. The game has one; a unit test uses the
// same one, reads its log through a sink and finds the rest by the API.
#pragma once

#include "Identity.hxx"
#include "Log.hxx"
#include "Notify.hxx"

namespace xlive {

struct Context {
	Identity id;   // the defaults until XLiveInitializeEx takes the sidecar's name (dll/DllMain.cxx)
	Log log;       // drops its lines until XLiveInitializeEx opens xlive.log
	Notifications notifications;

	// Made at the first call that asks, never freed (the game's threads outlive any teardown, DllMain.cxx), so every
	// ordinal answers from the game's first call, before or after XLiveInitializeEx.
	static Context& Process();
};

} // namespace xlive
