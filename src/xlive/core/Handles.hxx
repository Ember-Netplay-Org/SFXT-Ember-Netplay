// Ember's handles and the routing of the two handle ordinals (XLIVE_API §1.4). Sessions and notification listeners
// are Ember's and carry the tag 0xE3000000 | n. Content enumerators and access handles are Ember's kernel objects
// (Content.hxx, AUDIO). Every other handle (achievement, marketplace, friends and stats enumerators) is the compat
// stub's, so XCloseHandle (5251) and XEnumerate (5256) pass those on to it.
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

// The compat stub's own exports for handles that are not Ember's. XD fills them from sfxt_xlive_compat.dll
// (GetProcAddress by ordinal); in unit tests they stay null, and a foreign handle is then just invalid.
struct CompatRoutes {
	BOOL(__stdcall* closeHandle)(HANDLE hObject) = nullptr;                                    // compat 5251
	DWORD(__stdcall* enumerate)(HANDLE hEnum, void* pvBuffer, DWORD cbBuffer, DWORD* pcItemsReturned,
		PXOVERLAPPED pXOverlapped) = nullptr;                                                  // compat 5256
};

// Process-wide: the compat stub is loaded once, whichever Context a thread is on.
void SetCompatRoutes(const CompatRoutes& routes);
CompatRoutes GetCompatRoutes();

} // namespace xlive
