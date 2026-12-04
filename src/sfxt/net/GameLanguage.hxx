#pragma once

// Where SFTK.exe reads its language from (net/VoiceLanguage.hxx): language.cfg's first 3 bytes in the game folder (read
// through the file API, so the sidecar sees Ember's own served file), and the registry's Language value. One reader for
// the sidecar's fingerprint (GameData.cxx) and the launcher's seed of Ember's language.cfg.

#include <optional>
#include <string>

namespace sfxt::net {

struct LanguageSources {
	std::optional<std::string> cfg, registry;
	const char* Cfg() const { return cfg ? cfg->c_str() : nullptr; }
	const char* Registry() const { return registry ? registry->c_str() : nullptr; }
};

LanguageSources ReadLanguageSources(const std::wstring& game);

} // namespace sfxt::net
