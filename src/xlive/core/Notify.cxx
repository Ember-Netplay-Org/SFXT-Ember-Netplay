#include "Notify.hxx"

#include <algorithm>

namespace xlive {

void Notifications::AddListener(HANDLE h, ULONGLONG areas) {
	std::lock_guard<std::mutex> hold(lock_);
	listeners_[h].areas = areas;
}

bool Notifications::RemoveListener(HANDLE h) {
	std::lock_guard<std::mutex> hold(lock_);
	return listeners_.erase(h) == 1;
}

void Notifications::Post(DWORD id, ULONG_PTR param) {
	std::lock_guard<std::mutex> hold(lock_);
	PostLocked(id, param);
}

void Notifications::PostLocked(DWORD id, ULONG_PTR param) {
	for (auto& entry : listeners_) {
		Listener& l = entry.second;
		if (!(l.areas & NotifyAreaOf(id))) continue;
		if (l.queue.size() >= kMaxQueuedNotifications) l.queue.pop_front();
		l.queue.push_back(Message{id, param});
	}
}

bool Notifications::Next(HANDLE h, DWORD filter, DWORD* id, ULONG_PTR* param) {
	std::lock_guard<std::mutex> hold(lock_);
	auto it = listeners_.find(h);
	if (it == listeners_.end()) return false;
	if (!startupSent_) {
		startupSent_ = true;
		PostLocked(kNotifySigninChanged, kSigninChangedUser0);
		PostLocked(kNotifyLiveConnectionChanged, kLiveConnectionEstablished);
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
