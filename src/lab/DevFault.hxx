#pragma once

// SFXT_DEV_FAULT=<kind>[,<seconds>] (lab builds; docs/guides/DEV_SWITCHES.md): <seconds> (default 20) after the first
// presented frame the game thread faults on purpose, so the crash record (src/sfxt/CrashRecord) and the hang watchdog
// (src/sfxt/HangWatch) can be proven kind by kind. Kinds: av, thread (an access violation on a thread of its own), heap,
// stack, abort, terminate, purecall, parameter, hang (the frame pump sleeps 8 s). Game thread.

#include <cstdint>
#include <optional>

namespace sfxt::lab {

enum class DevFault : std::uint8_t { Av, Thread, Heap, Stack, Abort, Terminate, PureCall, Parameter, Hang };
struct DevFaultPlan {
	DevFault fault = DevFault::Av;
	int seconds = 20; // after the first presented frame
};

// Each presented frame (the sidecar's frame pump): the planned fault (DevSwitches::fault) when it is due. Nothing
// without a plan.
void DevFaultFrame(const std::optional<DevFaultPlan>& plan);

} // namespace sfxt::lab
