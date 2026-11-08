#include "Handles.hxx"

namespace xlive {
namespace {

std::mutex g_compatLock;
CompatRoutes g_compat;

uint32_t IndexOf(HANDLE h) { return static_cast<DWORD>(reinterpret_cast<uintptr_t>(h)) & ~kHandleTagMask; }

} // namespace

HANDLE HandleTable::Allocate(HandleKind kind) {
	std::lock_guard<std::mutex> hold(lock_);
	// At most a few dozen are open at once, so a free index is always near.
	while (open_.count(next_)) next_ = next_ == kMaxIndex ? 1 : next_ + 1;
	uint32_t index = next_;
	next_ = next_ == kMaxIndex ? 1 : next_ + 1;
	open_[index] = kind;
	return reinterpret_cast<HANDLE>(static_cast<uintptr_t>(kHandleTag | index));
}

std::optional<HandleKind> HandleTable::KindOf(HANDLE h) const {
	if (!IsEmberHandle(h)) return std::nullopt;
	std::lock_guard<std::mutex> hold(lock_);
	auto it = open_.find(IndexOf(h));
	if (it == open_.end()) return std::nullopt;
	return it->second;
}

bool HandleTable::Free(HANDLE h) {
	if (!IsEmberHandle(h)) return false;
	std::lock_guard<std::mutex> hold(lock_);
	return open_.erase(IndexOf(h)) == 1;
}

void SetCompatRoutes(const CompatRoutes& routes) {
	std::lock_guard<std::mutex> hold(g_compatLock);
	g_compat = routes;
}

CompatRoutes GetCompatRoutes() {
	std::lock_guard<std::mutex> hold(g_compatLock);
	return g_compat;
}

} // namespace xlive
