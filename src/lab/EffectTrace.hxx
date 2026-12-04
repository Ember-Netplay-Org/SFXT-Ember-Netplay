#pragma once

// lab/EffectTrace (SFXT_LAB_TRACE=<a>-<b>[,...]): every Vfx spawn (Vfx::Impl::Container slot 11), Vfx kill (Vfx::Impl::Actor
// slot 11), Vfx death (its alive word set to 0, slot 14), Eva effect creation (EmEffect slot 5) and Eva effect destruction (EmEffect slot 6) inside the updates of
// these battle frames, first play and replay alike, each with its caller, so the two plays of one update can be diffed
// line by line (the hunt for an effect a replay makes one update early: EMBER_ROLLBACK_INGAME.md, MSR/0 frame 938).
// Lines: `trace: <frame> <play|replay> <event> ... from C+0x...` (the caller as a preferred-base VA of the exe).
// It also counts, in every update, the Vfx spawns asked and refused (the container had no free slot or the effect was not
// made) and the Eva creations asked and refused (the effect pool full), for the lab's periodic effects line. The four
// slots are hooked in every lab process; outside the ranges the hooks only count. One per process. Lab only; Windows x86.

#include <cstdint>
#include <utility>
#include <vector>

#include "game/BattleAddresses.hxx"
#include "game/HookSet.hxx"
#include "game/battle/CallerScan.hxx"
#include "netplay/NetplayLog.hxx"

namespace sfxt::lab {

class EffectTrace {
public:
	EffectTrace(netplay::LogSink log, std::vector<std::pair<int, int>> ranges) : log_(std::move(log)), ranges_(std::move(ranges)) {}
	~EffectTrace();
	EffectTrace(const EffectTrace&) = delete;
	EffectTrace& operator=(const EffectTrace&) = delete;

	void InstallInto(game::HookSet& hooks, const game::BattleAddresses& addresses, const void* image = game::MainImage());
	struct Counts {
		std::uint32_t spawns = 0, spawnsRefused = 0, creations = 0, creationsRefused = 0, kills = 0, destroyed = 0;
	};
	const Counts& Read() const { return counts_; }
	void Reset() { counts_ = {}; }
	// The update about to run starts from the state saved for `frame`; `live`: its first play.
	void Update(int frame, bool live) {
		frame_ = frame;
		live_ = live;
	}

private:
	bool Tracing() const;
	void Line(const char* event, std::uintptr_t a, std::uintptr_t b, void* returnAddress) const;
	void Callers(const void* stack) const;
	static int** __fastcall SpawnShim(void* container, void* edx, int** out, int a3, int a4, int a5, void* a6);
	static void* __fastcall KillShim(void* actor, void* edx, int how);
	static void* __fastcall CreateShim(void* manager, void* edx, int resource, int b, int c);
	static int __fastcall DestroyShim(void* manager, void* edx, void* ecb);
	static void* __fastcall SetAliveShim(void* actor, void* edx, int alive);
	static void* __fastcall CancelShim(void* container, void* edx, int a, int b);

	static EffectTrace* s_owner;
	netplay::LogSink log_;
	std::vector<std::pair<int, int>> ranges_;
	const void* image_ = nullptr;
	Counts counts_;
	int frame_ = -1;
	bool live_ = true;
	void* spawn_ = nullptr;
	void* kill_ = nullptr;
	void* create_ = nullptr;
	void* destroy_ = nullptr;
	void* setAlive_ = nullptr;
	void* cancel_ = nullptr;
};

} // namespace sfxt::lab
