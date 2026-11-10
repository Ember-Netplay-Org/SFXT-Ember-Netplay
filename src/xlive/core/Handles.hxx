// Ember's handles (XLIVE_API §1.4). Sessions and notification listeners carry the tag 0xE3000000 | n. Content
// enumerators and access handles are kernel objects (Content.hxx, AUDIO). The offline enumerators (achievements,
// friends, stats, marketplace) are refused with the handle -1 (§10b, COMPAT), so XCloseHandle (5251) and XEnumerate
// (5256) need nothing else.
#pragma once

#include "XliveTypes.hxx"

#include <cstdint>
#include <map>
#include <mutex>
#include <optional>

namespace xlive {

enum class HandleKind : uint8_t {
	Listener,   // XNotifyCreateListener
	Session,    // XSessionCreate
};

inline bool IsEmberHandle(HANDLE h) {
	return (static_cast<DWORD>(reinterpret_cast<uintptr_t>(h)) & kHandleTagMask) == kHandleTag;
}

// Hands out tagged handles. n runs 1..0xFFFFFF and wraps, skipping any still open.
class HandleTable {
public:
	HANDLE Allocate(HandleKind kind);
	std::optional<HandleKind> KindOf(HANDLE h) const;
	// False for a handle that is not open.
	bool Free(HANDLE h);

private:
	static constexpr uint32_t kMaxIndex = ~kHandleTagMask;

	mutable std::mutex lock_;
	uint32_t next_ = 1;
	std::map<uint32_t, HandleKind> open_;
};

} // namespace xlive
