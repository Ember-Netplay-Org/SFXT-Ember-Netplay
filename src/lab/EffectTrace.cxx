#include "lab/EffectTrace.hxx"

#include <windows.h>

#include <intrin.h>

#include <cstdio>

#include <cassert>

namespace sfxt::lab {
namespace {

// The slots (IDA, Steam): Container::vf11 the spawn (S 0x87C960), Actor::vf11 the kill (S 0x87E7C0), EmEffect::vf5 the
// creation and vf6 the destruction (ParticleVisualComponent S 0x86FC50 and S 0x86FA10 call them), Actor::vf14 the alive
// word's setter (S 0x49BE30).
constexpr std::size_t kSpawnSlot = 11, kKillSlot = 11, kCreateSlot = 5, kDestroySlot = 6, kSetAliveSlot = 14, kCancelSlot = 22;

using SpawnFn = int**(__thiscall*)(void*, int**, int, int, int, void*);
using KillFn = void*(__thiscall*)(void*, int);
using CreateFn = void*(__thiscall*)(void*, int, int, int);
using DestroyFn = int(__thiscall*)(void*, void*);
using SetAliveFn = void*(__thiscall*)(void*, int);
using CancelFn = void*(__thiscall*)(void*, int, int);

void** Slot(game::Vtable v, std::size_t index, const void* image) {
	return reinterpret_cast<void**>(game::Resolve(v.va, image)) + index;
}

} // namespace

EffectTrace* EffectTrace::s_owner = nullptr;

EffectTrace::~EffectTrace() {
	if (s_owner == this) s_owner = nullptr;
}

void EffectTrace::InstallInto(game::HookSet& hooks, const game::BattleAddresses& a, const void* image) {
	assert(!s_owner && "EffectTrace: one per process");
	s_owner = this;
	image_ = image;
	const auto hook = [&](game::Vtable v, std::size_t index, auto shim, void** original, const char* name) {
		void** slot = Slot(v, index, image);
		hooks.AttachSlot(slot, reinterpret_cast<void*>(shim), original, name, *slot);
	};
	hook(a.objects.vfxContainer, kSpawnSlot, &SpawnShim, &spawn_, "trace.vfxSpawn");
	hook(a.objects.vfxActor, kKillSlot, &KillShim, &kill_, "trace.vfxKill");
	hook(a.effects.managerVtable, kCreateSlot, &CreateShim, &create_, "trace.evaCreate");
	hook(a.effects.managerVtable, kDestroySlot, &DestroyShim, &destroy_, "trace.evaDestroy");
	hook(a.objects.vfxActor, kSetAliveSlot, &SetAliveShim, &setAlive_, "trace.vfxSetAlive");
	hook(a.objects.vfxContainer, kCancelSlot, &CancelShim, &cancel_, "trace.vfxCancel");
}

bool EffectTrace::Tracing() const {
	for (const auto& [from, to] : ranges_)
		if (frame_ >= from && frame_ <= to) return true;
	return false;
}

void EffectTrace::Line(const char* event, std::uintptr_t a, std::uintptr_t b, void* returnAddress) const {
	const std::uintptr_t va = reinterpret_cast<std::uintptr_t>(returnAddress) - reinterpret_cast<std::uintptr_t>(image_) + game::kPreferredBase;
	netplay::Logf(log_, "trace: %d %s %s %08X %08X from C+%06X", frame_, live_ ? "play" : "replay", event, static_cast<unsigned>(a),
	              static_cast<unsigned>(b), static_cast<unsigned>(va));
}

int** __fastcall EffectTrace::SpawnShim(void* container, void*, int** out, int a3, int a4, int a5, void* a6) {
	EffectTrace& self = *s_owner;
	int** result = reinterpret_cast<SpawnFn>(self.spawn_)(container, out, a3, a4, a5, a6);
	++self.counts_.spawns;
	if (!out || !out[0]) ++self.counts_.spawnsRefused;
	if (self.Tracing()) {
		const int resource = a4 ? *reinterpret_cast<const int*>(static_cast<std::uintptr_t>(a4) + 48) : -1;
		self.Line("spawn", reinterpret_cast<std::uintptr_t>(container), reinterpret_cast<std::uintptr_t>(out ? out[0] : nullptr),
		          _ReturnAddress());
		netplay::Logf(self.log_, "trace: %d %s   resource %d", self.frame_, self.live_ ? "play" : "replay", resource);
		self.Callers(); // the spawn's issuer (a replay that never asks for a spawn shows as a missing path)
	}
	return result;
}

void* __fastcall EffectTrace::KillShim(void* actor, void*, int how) {
	EffectTrace& self = *s_owner;
	++self.counts_.kills;
	if (self.Tracing()) self.Line(how ? "kill(restore)" : "kill", reinterpret_cast<std::uintptr_t>(actor), 0, _ReturnAddress());
	return reinterpret_cast<KillFn>(self.kill_)(actor, how);
}

void* __fastcall EffectTrace::CreateShim(void* manager, void*, int resource, int b, int c) {
	EffectTrace& self = *s_owner;
	void* ecb = reinterpret_cast<CreateFn>(self.create_)(manager, resource, b, c);
	++self.counts_.creations;
	if (!ecb) ++self.counts_.creationsRefused;
	if (self.Tracing()) self.Line("create", reinterpret_cast<std::uintptr_t>(ecb), static_cast<std::uintptr_t>(resource), _ReturnAddress());
	return ecb;
}

int __fastcall EffectTrace::DestroyShim(void* manager, void*, void* ecb) {
	EffectTrace& self = *s_owner;
	++self.counts_.destroyed;
	if (self.Tracing()) self.Line("destroy", reinterpret_cast<std::uintptr_t>(ecb), 0, _ReturnAddress());
	return reinterpret_cast<DestroyFn>(self.destroy_)(manager, ecb);
}

// The game's frames above the hook (the exe's own, by their frame pointers), for a death's path.
void EffectTrace::Callers() const {
	void* frames[12] = {};
	const USHORT count = RtlCaptureStackBackTrace(1, 12, frames, nullptr);
	char line[400];
	int n = std::snprintf(line, sizeof line, "trace: %d %s   path", frame_, live_ ? "play" : "replay");
	const auto base = reinterpret_cast<std::uintptr_t>(image_);
	for (USHORT i = 0; i < count && n < 360; ++i) {
		const auto at = reinterpret_cast<std::uintptr_t>(frames[i]);
		if (at >= base && at < base + 0x1000000) n += std::snprintf(line + n, sizeof line - n, " C+%06X", static_cast<unsigned>(at - base + game::kPreferredBase));
	}
	netplay::Logf(log_, "%s", line);
}

// Container::vf22 (S 0x87C1B0, two stack words): the cancel requests of a cancelled move's objects, passed on as they are.
void* __fastcall EffectTrace::CancelShim(void* container, void*, int a, int b) {
	EffectTrace& self = *s_owner;
	if (self.Tracing()) {
		self.Line("cancel", reinterpret_cast<std::uintptr_t>(container), static_cast<std::uintptr_t>(a), _ReturnAddress());
		self.Callers();
	}
	return reinterpret_cast<CancelFn>(self.cancel_)(container, a, b);
}

// Only the deaths (alive set to 0): a spawn sets every object alive.
void* __fastcall EffectTrace::SetAliveShim(void* actor, void*, int alive) {
	EffectTrace& self = *s_owner;
	if (!alive && self.Tracing()) {
		self.Line("dies", reinterpret_cast<std::uintptr_t>(actor), 0, _ReturnAddress());
		self.Callers();
	}
	return reinterpret_cast<SetAliveFn>(self.setAlive_)(actor, alive);
}

} // namespace sfxt::lab
