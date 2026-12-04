#pragma once

// Who called into a hook, for a diagnostic line. The game keeps no frame pointers, so a backtrace (RtlCaptureStackBackTrace)
// stops at the first game frame; instead the words above the hook's return address are scanned for addresses inside the
// exe that follow a call instruction (E8 rel32, FF /2 with a register, a disp8 or a disp32 operand). Not an unwind: a
// stale return address left in a frame's locals shows too, so a path is read as "these calls are on the stack", in order
// from the innermost. Reads the exe's code bytes only. Windows x86.

#include <intrin.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "../BattleAddresses.hxx"

namespace sfxt::game {

struct CallerPath {
	std::array<std::uint32_t, 24> va{}; // preferred-base VAs of the exe, innermost first
	std::size_t count = 0;
};

class CallerScan {
public:
	explicit CallerScan(const void* image) : base_(reinterpret_cast<std::uintptr_t>(image)), size_(ImageSize(image)) {}

	// The calls on the stack from `stack` (a hook's _AddressOfReturnAddress()) up `words` words, never past the thread's
	// stack base (the TIB's, fs:[4]).
	CallerPath From(const void* stack, std::size_t words = 192) const {
		CallerPath path;
		const auto* word = static_cast<const std::uintptr_t*>(stack);
		const std::uintptr_t top = __readfsdword(4);
		words = std::min<std::size_t>(words, (top - reinterpret_cast<std::uintptr_t>(stack)) / sizeof *word);
		for (std::size_t i = 0; i < words && path.count < path.va.size(); ++i) {
			const std::uintptr_t at = word[i];
			if (at < base_ + 0x1000 + 6 || at >= base_ + size_) continue;
			const auto* code = reinterpret_cast<const std::uint8_t*>(at);
			const bool call = code[-5] == 0xE8 || (code[-2] == 0xFF && (code[-1] & 0x38) == 0x10) ||
			                  (code[-3] == 0xFF && (code[-2] & 0x38) == 0x10) || (code[-6] == 0xFF && (code[-5] & 0x38) == 0x10);
			if (call) path.va[path.count++] = static_cast<std::uint32_t>(at - base_ + kPreferredBase);
		}
		return path;
	}

private:
	// The loaded exe's SizeOfImage (its PE header), the span a caller's address must fall in.
	static std::uint32_t ImageSize(const void* image) {
		const auto* bytes = static_cast<const std::uint8_t*>(image);
		std::uint32_t pe = 0, size = 0;
		std::memcpy(&pe, bytes + 0x3C, sizeof pe);
		std::memcpy(&size, bytes + pe + 0x50, sizeof size);
		return size;
	}

	std::uintptr_t base_;
	std::uint32_t size_;
};

} // namespace sfxt::game
