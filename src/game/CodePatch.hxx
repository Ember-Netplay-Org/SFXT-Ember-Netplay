#pragma once

// Byte patches on the game's code, and the pattern search that finds the few sites no address table names
// (docs/design/EMBER_ROLLBACK_CORE.md sections 4.11 and 5.2). A pattern is bytes with -1 for "any byte"; a patch is found
// once by its pattern, then applied and reverted under one VirtualProtect each, and only ever over the bytes it was made
// for. Includes: Windows. No logging: every outcome is a value, the caller says what it means.
//
// The search is FRaccie's FindCode (src/sfxt/Sidecar.cxx, MIT, see LICENSE) and the write is his PatchCode
// (src/sfxt/PatchCode.hxx), with the checks made explicit.

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace sfxt::game {

// Where a pattern occurs: the first place and how many places. A patch wants exactly one.
struct CodeMatch {
	std::uint8_t* first = nullptr;
	std::size_t count = 0;
};

// True when the memory at `at` holds the pattern (-1 matches any byte). `at` must be readable for pattern.size() bytes.
bool PatternMatchesAt(std::span<const short> pattern, const std::uint8_t* at);

// Every occurrence of the pattern inside the region.
CodeMatch FindCode(std::span<const short> pattern, std::span<std::uint8_t> region);

// Every occurrence inside the executable sections of the PE image loaded at `image`.
CodeMatch FindCodeInImage(std::span<const short> pattern, const void* image);

class CodePatch {
public:
	enum class Found { NotFound, Found, Ambiguous };
	enum class Applied { Ok, NotFound, AlreadyApplied, Mismatch, ProtectFailed };

	// `bytes` replace the code at pattern-match + offset. The pattern bytes there must be concrete (no -1): they are the
	// bytes the patch expects to find and puts back. A patch whose range holds a wildcard or leaves the pattern is
	// invalid and never finds anything.
	CodePatch(const char* name, std::span<const short> pattern, std::size_t offset, std::span<const std::uint8_t> bytes);

	// Exactly one match in the region (or in the image's executable sections), else not Found. Finding again forgets an
	// earlier site; it is refused while the patch is applied.
	Found Find(std::span<std::uint8_t> region);
	Found FindInImage(const void* image);

	// Writes the bytes after checking the site still holds the expected ones. Revert writes the expected bytes back,
	// again only over the bytes the patch wrote.
	Applied Apply();
	bool Revert();
	bool IsApplied() const { return applied_; }
	const std::string& Name() const { return name_; }
	std::uint8_t* Site() const { return site_; }

private:
	Found Settle(const CodeMatch& match);
	bool Write(std::span<const std::uint8_t> to);

	std::string name_;
	std::span<const short> pattern_;
	std::size_t offset_;
	std::span<const std::uint8_t> bytes_;
	std::vector<std::uint8_t> expected_;
	std::uint8_t* site_ = nullptr;
	bool valid_ = false;
	bool applied_ = false;
};

} // namespace sfxt::game
