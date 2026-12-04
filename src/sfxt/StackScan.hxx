#pragma once

// A thread's stack as the crash record (CrashRecord) and the hang watchdog (HangWatch) read it: not an unwind, a scan of
// the words from esp up for addresses inside executable code (which code called in), each named "module+offset"
// (game/ModulePlace). Reads only; no heap, no lock: a crash handler and a suspended thread's copy both use it.

#include <cstddef>
#include <cstdint>

namespace sfxt::stack {

constexpr int kWords = 2048;  // the stack scanned, from esp
constexpr int kCallers = 24;  // code addresses named at most

// The words from `esp` to the end of its stack region, at most kWords, at *words; 0 when esp is not readable.
int Words(std::uintptr_t esp, const std::uint32_t*& words);

// `address` lies in executable memory.
bool IsCode(std::uintptr_t address);

// For each of the first kCallers code addresses among `count` stack words: line(offset from esp, "module+offset").
template <class F> void ForEachCaller(const std::uint32_t* words, int count, F&& line);

// "module+offset" of `address` into `out` (game::Where).
void Name(std::uintptr_t address, char* out, std::size_t size);

template <class F> void ForEachCaller(const std::uint32_t* words, int count, F&& line) {
	char at[160];
	for (int i = 0, shown = 0; i < count && shown < kCallers; ++i) {
		if (!IsCode(words[i])) continue;
		Name(words[i], at, sizeof at);
		line(i * 4, at);
		++shown;
	}
}

} // namespace sfxt::stack
