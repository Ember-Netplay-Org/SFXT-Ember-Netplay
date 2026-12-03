#pragma once

#include <windows.h>

#include "EffectState.hxx"

// Holds the Eva manager's three critical sections for a Save or Restore, in the game's own order: the effect pool and
// live list (+0xD8), then the node pool (+0x6C), then the element pool (+0x84). EmEffect::vf5 takes +0xD8 and then the
// node lock inside it, and a tick frees nodes and their elements under +0x6C, so this order cannot deadlock against a
// creator on another thread (design 8.a). Win32 only: the unit tests do not include it.
namespace sfxt::game {

class EvaLockGuard {
public:
	EvaLockGuard(GameMemory memory, GameAddress manager)
	    : locks_{Lock(memory, manager, eva::kEffectLock), Lock(memory, manager, eva::kNodeLock), Lock(memory, manager, eva::kElementLock)} {
		for (CRITICAL_SECTION* lock : locks_) EnterCriticalSection(lock);
	}
	~EvaLockGuard() {
		for (auto it = locks_.rbegin(); it != locks_.rend(); ++it) LeaveCriticalSection(*it);
	}
	EvaLockGuard(const EvaLockGuard&) = delete;
	EvaLockGuard& operator=(const EvaLockGuard&) = delete;

private:
	static CRITICAL_SECTION* Lock(GameMemory memory, GameAddress manager, GameAddress offset) {
		return reinterpret_cast<CRITICAL_SECTION*>(memory.At(manager + offset));
	}
	std::array<CRITICAL_SECTION*, 3> locks_;
};

} // namespace sfxt::game
