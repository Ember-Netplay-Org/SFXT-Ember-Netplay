#pragma once

// SFxT Ember's build id, which a room is for (docs/design/PUBLIC_ROOMS.md, "Build ids"): "sfxt/<version>/<data>", the
// version this build carries and 16 hex digits of the game data's fingerprint (SfxtGame.cxx's ReadBuildId hashes the
// exe, the data, the roster and the Versus setting). Two copies share a room only when their ids are equal. The rules a
// room's picks are judged by are compiled into a build (SfxtCatalog), so every id of one version shares them: that
// version's family, "sfxt/<version>/", is what a public room host serves and what the room supervisor's build key names.

#include "Version.hxx"

#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>

namespace sfxte::room {

inline constexpr std::size_t kDataDigits = 16;

// "sfxt/<version>/", one text in the binary (the VPS kit's stage.sh finds it there).
inline constexpr const char* kBuildFamily = "sfxt/" SFXT_EMBER_VERSION "/";

inline std::string BuildFamily()
{
	return kBuildFamily;
}

// This version's id for game data hashed to `data`.
inline std::string BuildId(std::uint64_t data)
{
	char digits[kDataDigits + 1];
	std::snprintf(digits, sizeof digits, "%016llx", static_cast<unsigned long long>(data));
	return BuildFamily() + digits;
}

// Whether `id` is a build id of this version: the family, then 16 lowercase hex digits and nothing more.
inline bool InBuildFamily(std::string_view id)
{
	const std::string family = BuildFamily();
	if (id.size() != family.size() + kDataDigits || id.substr(0, family.size()) != family) return false;
	for (const char digit : id.substr(family.size()))
		if (!((digit >= '0' && digit <= '9') || (digit >= 'a' && digit <= 'f'))) return false;
	return true;
}

} // namespace sfxte::room
