// The sidecar's word to the launcher about the game's start (notes/sfxt/SAVES_AND_VERSIONS.md 4C rows 9 and 12): one line in
// <data dir>\sfxt-start.txt, "<word> <process id>", which the launcher reads while it waits for the game it started and
// takes only from that process. "ready": Ember's hooks are in. "exe-unknown": the sidecar does not know this SFTK.exe and
// hooked nothing. "hooks-failed": its hooks did not go in, so the game would run without Ember. No word from the process by
// the time it ends: it ended before the sidecar ran. Header-only; file I/O through the C runtime (the sidecar writes it
// from DllMain), no Windows includes.
#pragma once

#include <cstdio>
#include <cstring>
#include <string>

namespace sfxt::startsignal {

enum class Signal { None, Ready, ExeUnknown, HooksFailed };

constexpr const wchar_t* kFile = L"sfxt-start.txt";

inline const char* Word(Signal s) {
	switch (s) {
	case Signal::Ready: return "ready";
	case Signal::ExeUnknown: return "exe-unknown";
	case Signal::HooksFailed: return "hooks-failed";
	case Signal::None: break;
	}
	return "";
}

// The word in `text` when it comes from process `pid`, else None.
inline Signal Parse(const std::string& text, unsigned long pid) {
	for (Signal s : {Signal::Ready, Signal::ExeUnknown, Signal::HooksFailed}) {
		const std::string line = std::string(Word(s)) + " " + std::to_string(pid);
		if (!text.compare(0, line.size(), line) && (text.size() == line.size() || text[line.size()] == '\r' || text[line.size()] == '\n'))
			return s;
	}
	return Signal::None;
}

inline std::wstring PathIn(const std::wstring& dataDir) { return dataDir + L"\\" + kFile; }

// The sidecar's side, for its own process: false when the file could not be written (the launcher then reads no word, as
// for a game that ended before the sidecar ran, but only once the game has ended).
inline bool Write(const std::wstring& dataDir, Signal s, unsigned long pid) {
	std::FILE* f = nullptr;
	if (dataDir.empty() || _wfopen_s(&f, PathIn(dataDir).c_str(), L"wb") || !f) return false;
	const bool ok = std::fprintf(f, "%s %lu", Word(s), pid) > 0;
	return std::fclose(f) == 0 && ok;
}

// The launcher's side: the word process `pid` has written so far (None while there is none).
inline Signal Read(const std::wstring& dataDir, unsigned long pid) {
	std::FILE* f = nullptr;
	if (dataDir.empty() || _wfopen_s(&f, PathIn(dataDir).c_str(), L"rb") || !f) return Signal::None;
	char text[48] = {};
	std::fread(text, 1, sizeof text - 1, f);
	std::fclose(f);
	return Parse(text, pid);
}

} // namespace sfxt::startsignal
