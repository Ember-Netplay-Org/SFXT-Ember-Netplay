// The game's voice language, as SFTK.exe decides it, for the game data fingerprint (GameData.cxx): it is per machine and part
// of the sim (0x8AAFE0 picks some lines by it, through 0x795AB0 at 0x8AB3B8, and the cue lengths a voice stub ends on
// differ by language: RYU cue 0 2396 ms Japanese, 2479 ms English), so peers with different voices would desync.
// C 0x7956E0 (fix11.exe.i64; cached in 0x132EAD4 by 0x795AB0, which 0x8AAFE0 tests against 0, Japanese): the first 3
// bytes of language.cfg (opened relative: the game sets the current directory to the exe folder at 0x56C480), one of
// the 13 names below (index 0 Japanese); else, when the file is missing, short or names none of them,
// HKLM\SOFTWARE\CAPCOM\Street Fighter X Tekken "Language" starting "1041" (else another language; English when the key
// is missing). Never forced: the same setting is the UI language.
#pragma once
#include <cstring>

namespace sfxt::net {

constexpr const char* kGameLanguages[13] = {"JPN", "ENG", "FRA", "ITA", "GER", "SPA", "KOR", "RUS", "POL", "CHT", "CHS", "POR", "CZE"};

// cfg: language.cfg's first 3 bytes (null when the file is missing or shorter); registry: its Language value (null
// when missing).
inline bool JapaneseVoices(const char* cfg, const char* registry) {
	if (cfg)
		for (const char* name : kGameLanguages)
			if (!strncmp(cfg, name, 3)) return name == kGameLanguages[0];
	return registry && !strncmp(registry, "1041", 4);
}

// Ember's own language.cfg (Kate, 2026-12-04; notes/sfxt/SAVES_AND_VERSIONS.md B.2): the language is Ember's setting, written
// once by the launcher into the patch overlay and served at the game's language.cfg (patch/Redirect), so the game never
// reads the registry key another install shares, and the game folder is never written. Seeded from the game's choice as
// it stands: language.cfg's name when it names one, else the registry value as a Windows language id (1041 Japanese, as
// the game reads it; the other ids by their language, which only the Japanese one is verified to match in the exe),
// else English.
inline const char* SeedLanguage(const char* cfg, const char* registry) {
	if (cfg)
		for (const char* name : kGameLanguages)
			if (!strncmp(cfg, name, 3)) return name;
	struct Id { const char *lcid, *language; };
	constexpr Id kIds[] = {{"1041", "JPN"}, {"1033", "ENG"}, {"2057", "ENG"}, {"1036", "FRA"}, {"1040", "ITA"}, {"1031", "GER"},
	                       {"3082", "SPA"}, {"1034", "SPA"}, {"1042", "KOR"}, {"1049", "RUS"}, {"1045", "POL"}, {"1028", "CHT"},
	                       {"2052", "CHS"}, {"1046", "POR"}, {"2070", "POR"}, {"1029", "CZE"}};
	if (registry)
		for (const Id& id : kIds)
			if (!strncmp(registry, id.lcid, 4)) return id.language;
	return "ENG";
}

// The game's language (one of kGameLanguages, as SeedLanguage gives it) as Ember's interface names a game's language: the
// library's codes (common/GameLanguage.hxx, SF4's: JPN ENG FRA ITA GER SPA KOR RUS POL DUT CHI CZE BRA). The same three
// letters where both games have the language; POR is BRA (Ember's one Portuguese is Brazilian) and CHS is CHI (Simplified
// Chinese); CHT and anything else is empty, which leaves Automatic to Windows (Ember has no Traditional Chinese).
inline const char* InterfaceLanguage(const char* game) {
	if (!game) return "";
	struct Name { const char *game, *ember; }; // not "interface": windows.h defines it as struct
	constexpr Name kNames[] = {{"JPN", "JPN"}, {"ENG", "ENG"}, {"FRA", "FRA"}, {"ITA", "ITA"}, {"GER", "GER"},
	                           {"SPA", "SPA"}, {"KOR", "KOR"}, {"RUS", "RUS"}, {"POL", "POL"}, {"CZE", "CZE"},
	                           {"POR", "BRA"}, {"CHS", "CHI"}};
	for (const Name& name : kNames)
		if (!strncmp(game, name.game, 3)) return name.ember;
	return "";
}

// The file's name, at the game folder's root and in the overlay.
constexpr const wchar_t* kLanguageFile = L"language.cfg";
} // namespace sfxt::net
