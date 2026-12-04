#include "Notify.hxx"

#include <algorithm>

namespace xlive {
namespace {

uint32_t IndexOf(HANDLE h) { return static_cast<DWORD>(reinterpret_cast<uintptr_t>(h)) & ~kHandleTagMask; }

} // namespace

HANDLE Notifications::AddListener(ULONGLONG areas) {
	std::lock_guard<std::mutex> hold(lock_);
	// At most a few are open at once, so a free index is always near.
	while (listeners_.count(next_)) next_ = next_ == kMaxIndex ? 1 : next_ + 1;
	const uint32_t index = next_;
	next_ = next_ == kMaxIndex ? 1 : next_ + 1;
	listeners_[index].areas = areas;
	return reinterpret_cast<HANDLE>(static_cast<uintptr_t>(kHandleTag | index));
}

bool Notifications::RemoveListener(HANDLE h) {
	if (!IsEmberHandle(h)) return false;
	std::lock_guard<std::mutex> hold(lock_);
	return listeners_.erase(IndexOf(h)) == 1;
}

void Notifications::Post(DWORD id, ULONG_PTR param) {
	for (auto& entry : listeners_) {
		Listener& l = entry.second;
		if (!(l.areas & NotifyAreaOf(id))) continue;
		l.queue.push_back(Message{id, param});
	}
}

bool Notifications::Next(HANDLE h, DWORD filter, DWORD* id, ULONG_PTR* param) {
	if (!IsEmberHandle(h)) return false;
	std::lock_guard<std::mutex> hold(lock_);
	auto it = listeners_.find(IndexOf(h));
	if (it == listeners_.end()) return false;
	if (!startupSent_) {
		startupSent_ = true;
		Post(kNotifySigninChanged, kSigninChangedUser0);
		Post(kNotifyLiveConnectionChanged, kLiveConnectionEstablished);
	}
	std::deque<Message>& queue = it->second.queue;
	auto message = std::find_if(queue.begin(), queue.end(), [filter](const Message& m) { return !filter || m.id == filter; });
	if (message == queue.end()) return false;
	if (id) *id = message->id;
	if (param) *param = message->param;
	queue.erase(message);
	return true;
}

} // namespace xlive
