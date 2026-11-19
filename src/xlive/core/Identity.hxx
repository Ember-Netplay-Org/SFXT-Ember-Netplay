// Who this xlive signs in as (BUILD_PLAN §2 I1, I11). The rules are a pure function of their inputs, so the tests
// check every branch without touching the environment; IdentityFromEnvironment gathers the inputs in the game.
//
//   XUID: SFXT_XUID (hex) if set; else 0x0009_0000_E2E0_0000 | SFXT_INSTANCE if that is set; else
//         0x0009 << 48 | (FNV1a64(MachineGuid ‖ name) & 0xFFFF_FFFF_FFFF).
//   name: SFXT_NAME (CleanUserName); else the player name saved in Settings (ember-settings.json in the data folder),
//         else the Windows user name, each by DisplayName; else "Player". NAME: the hash above takes SFXT_NAME, else
//         the Windows user name, never the saved one, so a rename keeps the XUID.
// The offline XUID stays the compat stub's, so saves keep loading (XLIVE_API §1.2).
#pragma once

#include "Context.hxx"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

namespace xlive {

// The online range XLLN used too (its XUID was 0x00090000321b3188, XLIVE_API §11).
constexpr uint64_t kXuidOnlinePrefix = 0x0009ull << 48;
constexpr uint64_t kXuidHashMask = 0xFFFFFFFFFFFFull;   // the low 48 bits under the prefix
// E2e instances: a fixed, readable XUID per instance number, so logs from two runs line up.
constexpr uint64_t kXuidInstanceBase = 0x00090000E2E00000ull;
constexpr uint64_t kXuidInstanceMask = 0xFFFFF;          // the zero nibbles of the base
constexpr const char* kDefaultUserName = "Player";

// The raw inputs, as read from the environment, the user and the registry. Unset means not present.
struct IdentitySources {
	std::optional<std::string> xuidHex;    // SFXT_XUID
	std::optional<std::string> instance;   // SFXT_INSTANCE (decimal)
	std::optional<std::string> name;       // SFXT_NAME
	std::optional<std::string> savedName;  // NAME: player.displayName in ember-settings.json, as the sidecar saved it
	std::string windowsUser;               // GetUserNameW, already narrowed to ASCII (other characters dropped)
	std::string machineGuid;               // HKLM\SOFTWARE\Microsoft\Cryptography\MachineGuid, empty if unreadable
};

uint64_t Fnv1a64(const std::string& bytes);
// Printable ASCII only (other characters dropped), cut to kMaxUserName; "Player" when nothing is left. The XUID hash's
// rule (I1): it never changes, or XUIDs would.
std::string CleanUserName(const std::string& name);
// NAME: a player name as the game and the room show it, the room's own rule (room::CleanName): printable ASCII without
// the spaces around it, cut to kMaxUserName; nothing when nothing is left. Startup and EmberNet_SetName both use it.
std::optional<std::string> DisplayName(const std::string& name);
Identity MakeIdentity(const IdentitySources& sources);
// NAME: player.displayName of an ember-settings.json document (the sidecar's EmberSettings, version 1); nothing when
// the text is not that document, or the name is not one the sidecar loads (text, 1..31 bytes, no control bytes).
std::optional<std::string> SavedDisplayName(const std::string& json);

IdentitySources ReadIdentitySources();
inline Identity IdentityFromEnvironment() { return MakeIdentity(ReadIdentitySources()); }

} // namespace xlive
