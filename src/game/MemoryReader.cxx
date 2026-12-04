// Reading the game's own data structures (MemoryReader.hxx).
#include "MemoryReader.hxx"

#include <windows.h>

namespace sfxt::game {

namespace {

class Process final : public MemoryReader {
public:
	bool Read(std::uintptr_t address, void* out, std::size_t size) const override {
		SIZE_T read = 0;
		return address && ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address), out, size, &read) && read == size;
	}
};

} // namespace

const MemoryReader& ProcessMemory() {
	static const Process process;
	return process;
}

std::optional<std::string> msvc::ReadShortString(const MemoryReader& memory, std::uintptr_t address) {
	const auto size = memory.Get<std::uint32_t>(address + kStringSize);
	const auto capacity = memory.Get<std::uint32_t>(address + kStringCapacity);
	if (!size || !capacity || *size >= kStringSso || *capacity < *size) return std::nullopt;
	std::uintptr_t text = address;
	if (*capacity >= kStringSso) {
		const auto pointer = memory.Get<std::uint32_t>(address);
		if (!pointer) return std::nullopt;
		text = *pointer;
	}
	std::string value(*size, ' ');
	if (*size && !memory.Read(text, value.data(), *size)) return std::nullopt;
	return value;
}

} // namespace sfxt::game
