// Synthetic memory for the game layer's tests: a page of readable, writable, executable memory, and a PE image built in
// one (headers, one executable section over the rest) at the size the real exe's code addresses need.
#pragma once

#include <windows.h>

#include <cstdint>
#include <cstring>
#include <initializer_list>

#include "test_support.hxx"

namespace sfxt_test {

class ExecMemory {
public:
	explicit ExecMemory(std::size_t size) : size_(size) {
		bytes_ = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, size, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
		CHECK(bytes_ != nullptr);
	}
	ExecMemory(const ExecMemory&) = delete;
	ExecMemory& operator=(const ExecMemory&) = delete;
	~ExecMemory() { VirtualFree(bytes_, 0, MEM_RELEASE); }

	std::uint8_t* At(std::size_t offset) const { return bytes_ + offset; }
	std::size_t Size() const { return size_; }
	void Put(std::size_t offset, std::initializer_list<std::uint8_t> code) {
		std::memcpy(bytes_ + offset, code.begin(), code.size());
	}

private:
	std::uint8_t* bytes_;
	std::size_t size_;
};

// A PE image with the given link time, whose code section (RVA 0x1000) covers the rest of the memory.
class FakeImage : public ExecMemory {
public:
	static constexpr std::size_t kSize = 0x500000;

	explicit FakeImage(DWORD linkTime, std::size_t size = kSize) : ExecMemory(size) {
		auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(At(0));
		dos->e_magic = IMAGE_DOS_SIGNATURE;
		dos->e_lfanew = 0x80;
		auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(At(0x80));
		nt->Signature = IMAGE_NT_SIGNATURE;
		nt->FileHeader.TimeDateStamp = linkTime;
		nt->FileHeader.NumberOfSections = 1;
		nt->FileHeader.SizeOfOptionalHeader = sizeof(IMAGE_OPTIONAL_HEADER32);
		nt->OptionalHeader.SizeOfImage = static_cast<DWORD>(size);
		auto* section = IMAGE_FIRST_SECTION(nt);
		std::memcpy(section->Name, ".text", 6);
		section->VirtualAddress = 0x1000;
		section->Misc.VirtualSize = static_cast<DWORD>(size - 0x1000);
		section->Characteristics = IMAGE_SCN_MEM_EXECUTE | IMAGE_SCN_MEM_READ | IMAGE_SCN_CNT_CODE;
	}
	IMAGE_NT_HEADERS* Nt() const { return reinterpret_cast<IMAGE_NT_HEADERS*>(At(0x80)); }
};

} // namespace sfxt_test
