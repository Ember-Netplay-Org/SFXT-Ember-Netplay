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

} // namespace xlive
