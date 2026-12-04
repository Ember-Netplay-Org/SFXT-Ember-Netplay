#pragma once

#include <windows.h>

#include "EffectState.hxx"
#include "TraceState.hxx"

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

// Holds the sword trails' engine's one critical section (+0x184; its create, slot 2, and destroy, slot 3, take it) for a
// TraceState Save or Restore.
class TraceLockGuard {
public:
	TraceLockGuard(GameMemory memory, GameAddress engine)
	    : lock_(reinterpret_cast<CRITICAL_SECTION*>(memory.At(engine + trace_engine::kLock))) {
		EnterCriticalSection(lock_);
	}
	~TraceLockGuard() { LeaveCriticalSection(lock_); }
	TraceLockGuard(const TraceLockGuard&) = delete;
	TraceLockGuard& operator=(const TraceLockGuard&) = delete;

private:
	CRITICAL_SECTION* lock_;
};

} // namespace sfxt::game
