// Notification listeners (XLIVE_API §5). The game makes two (areas 0xEF at XLive init, never polled, and 0xA7, drained
// every frame by 0x5CCB80 / C 0x5CC9D0) and reacts to a few ids in vf22. Nothing waits on one: sign-in is polled. Ember
// still sends what XLLN sent, SIGNINCHANGED and LIVE_CONNECTIONCHANGED, once, on the first XNotifyGetNext (D14), and
// keeps a queue per listener (the two startup messages are all that is ever posted). Listener handles carry the tag 0xE3000000 | n.
#pragma once

#include "XliveTypes.hxx"

#include <cstdint>
#include <deque>
#include <map>
#include <mutex>

namespace xlive {

// SIGNINCHANGED's parameter: the mask of users whose sign-in changed (user 0).
constexpr ULONG_PTR kSigninChangedUser0 = 1;
// LIVE_CONNECTIONCHANGED's parameter: XONLINE_S_LOGON_CONNECTION_ESTABLISHED in the GFWL SDK. The game's handler
// ignores the id (XLIVE_API §5), so the value only has to look like a real logon.
constexpr ULONG_PTR kLiveConnectionEstablished = 0x001510F0;

inline bool IsEmberHandle(HANDLE h) {
	return (static_cast<DWORD>(reinterpret_cast<uintptr_t>(h)) & kHandleTagMask) == kHandleTag;
}

class Notifications {
public:
	// A tagged handle; n runs 1..0xFFFFFF and wraps, skipping any still open.
	HANDLE AddListener(ULONGLONG areas);
	// False for a handle that is not open.
	bool RemoveListener(HANDLE h);

	// Pops the listener's oldest message (filter 0) or its oldest with that id. The first call on any listener posts
	// the startup messages first. False for an unknown handle or an empty queue.
	bool Next(HANDLE h, DWORD filter, DWORD* id, ULONG_PTR* param);

private:
	struct Message {
		DWORD id = 0;
		ULONG_PTR param = 0;
	};
	struct Listener {
		ULONGLONG areas = 0;
		std::deque<Message> queue;
	};

	static constexpr uint32_t kMaxIndex = ~kHandleTagMask;

	void Post(DWORD id, ULONG_PTR param);

	std::mutex lock_;
	uint32_t next_ = 1;
	std::map<uint32_t, Listener> listeners_;
	bool startupSent_ = false;
};

} // namespace xlive
