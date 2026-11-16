// The port base B and its window (BUILD_PLAN §2 I4, I11). B..B+15 are this instance's loopback ports, so B is usable
// when 1024 <= B and B+15 <= 65535; anything else counts as unset and B is 17000.
//
// This is the single rule for SFXT_BRIDGE_PORT: the sidecar's ParsePortBase (src/sfxt/Instance.cxx) applies the same
// window. Under D24 xlive.dll has no import on the sidecar, so the two copies are kept equal by hand; change both.
#pragma once

#include <cstdint>

namespace xlive {

constexpr uint16_t kDefaultBridgePort = 17000;   // B when SFXT_BRIDGE_PORT is unset or unusable (I11)
constexpr uint32_t kPortsPerInstance = 16;       // B..B+15 (I4)
constexpr uint32_t kMinPortBase = 1024;
constexpr uint32_t kMaxPortBase = 65536 - kPortsPerInstance;   // 65520

constexpr bool UsablePortBase(unsigned long base) { return base >= kMinPortBase && base <= kMaxPortBase; }

// The sidecar<->xlive barrier that orders the sidecar's default-base probe write before this DLL reads SFXT_BRIDGE_PORT
// (the probe runs on a detached sidecar thread; without this xlive could dial 17000 while the probe is resolving a
// different base). D24 keeps this DLL free of any sidecar import, so the two agree on this Win32 named-event name by a
// hand-kept copy, like the SFXT_BRIDGE_PORT window above. The sidecar's copy is src/sfxt/Instance.hxx
// (kPortReadyEventName); change both together. kPortReadyWaitMs bounds the wait so a run with no sidecar (the probe
// never signals, e.g. the game's own xlive or a unit test) still proceeds, just with the pre-probe default.
constexpr wchar_t kPortReadyEventName[] = L"Local\\SfxtBridgePortReady";
constexpr unsigned long kPortReadyWaitMs = 5000;

} // namespace xlive
