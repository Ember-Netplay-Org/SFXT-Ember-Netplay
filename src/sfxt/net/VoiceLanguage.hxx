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

} // namespace sfxt::net
