#include "CodePatch.hxx"

#include <windows.h>

#include <cstring>

namespace sfxt::game {

bool PatternMatchesAt(std::span<const short> pattern, const std::uint8_t* at) {
	for (std::size_t i = 0; i < pattern.size(); ++i) {
		if (pattern[i] >= 0 && at[i] != pattern[i]) return false;
	}
	return true;
}

CodeMatch FindCode(std::span<const short> pattern, std::span<std::uint8_t> region) {
	CodeMatch match;
	if (pattern.empty()) return match;
	for (std::size_t o = 0; o + pattern.size() <= region.size(); ++o) {
		if (!PatternMatchesAt(pattern, region.data() + o)) continue;
		if (!match.count++) match.first = region.data() + o;
	}
	return match;
}

CodeMatch FindCodeInImage(std::span<const short> pattern, const void* image) {
	const auto* base = static_cast<const std::uint8_t*>(image);
	const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
	const IMAGE_SECTION_HEADER* section = IMAGE_FIRST_SECTION(nt);
	CodeMatch total;
	for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
		if (!(section[i].Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
		auto* begin = const_cast<std::uint8_t*>(base) + section[i].VirtualAddress;
		const CodeMatch here = FindCode(pattern, {begin, section[i].Misc.VirtualSize});
		if (here.count && !total.count) total.first = here.first;
		total.count += here.count;
	}
	return total;
}

CodePatch::CodePatch(const char* name, std::span<const short> pattern, std::size_t offset, std::span<const std::uint8_t> bytes)
	: name_(name), pattern_(pattern), offset_(offset), bytes_(bytes) {
	valid_ = !bytes.empty() && offset + bytes.size() <= pattern.size();
	for (std::size_t i = 0; valid_ && i < bytes.size(); ++i) {
		const short original = pattern[offset + i];
		valid_ = original >= 0;
		expected_.push_back(static_cast<std::uint8_t>(original));
	}
}

CodePatch::Found CodePatch::Settle(const CodeMatch& match) {
	site_ = nullptr;
	if (!valid_ || applied_ || match.count == 0) return Found::NotFound;
	if (match.count > 1) return Found::Ambiguous;
	site_ = match.first + offset_;
	return Found::Found;
}

CodePatch::Found CodePatch::Find(std::span<std::uint8_t> region) {
	return Settle(FindCode(pattern_, region));
}

CodePatch::Found CodePatch::FindInImage(const void* image) {
	return Settle(FindCodeInImage(pattern_, image));
}

bool CodePatch::Write(std::span<const std::uint8_t> to) {
	DWORD protect;
	if (!VirtualProtect(site_, to.size(), PAGE_EXECUTE_READWRITE, &protect)) return false;
	std::memcpy(site_, to.data(), to.size());
	VirtualProtect(site_, to.size(), protect, &protect);
	FlushInstructionCache(GetCurrentProcess(), site_, to.size());
	return true;
}

CodePatch::Applied CodePatch::Apply() {
	if (!site_) return Applied::NotFound;
	if (applied_) return Applied::AlreadyApplied;
	if (std::memcmp(site_, expected_.data(), expected_.size()) != 0) return Applied::Mismatch;
	if (!Write(bytes_)) return Applied::ProtectFailed;
	applied_ = true;
	return Applied::Ok;
}

bool CodePatch::Revert() {
	if (!applied_ || std::memcmp(site_, bytes_.data(), bytes_.size()) != 0) return false;
	if (!Write(expected_)) return false;
	applied_ = false;
	return true;
}

} // namespace sfxt::game
