#pragma once

// lab/LabProbe: the lab's view of every save, load and frame the synctest makes (docs/design/EMBER_ROLLBACK_CORE.md
// sections 2.2 "X1 in the first in-game synctest", 4.10 and 7). It is the BattleGame the SyncTester drives: each call goes
// to GameBattle unchanged, and the probe measures around it:
//   - the whole save and the whole load, timed (LabClock), beside GameBattle's per-step times;
//   - the depth of every check (the replayed frames between a load and the next live frame), per depth;
//   - with X1 on, the frame key's lines (the state-graft engineer's list): per save `x1: save F key {lo,hi} vfx N
//     stamped-after K` (K: live Vfx objects with a spawn id above hi), per load `x1: restore F killed K kept M dangling D`
//     (D: live Vfx objects with a spawn id above the restored key's hi, which must stay 0), from a census of every Vfx
//     container's two live lists.
// Reads the game, never writes it. Game thread only.

#include <array>
#include <cstdint>
#include <string>

#include "battle/GameBattle.hxx"
#include "lab/LabClock.hxx"
#include "netplay/BattleGame.hxx"
#include "netplay/NetplayLog.hxx"

namespace sfxt::lab {

// The Vfx objects the containers list (Vfx::Impl::Container +0x87C and +0x888), and how many carry a spawn id (slot 13,
// what Container slot 7 compares) above a key's high word.
struct VfxCensus {
	int containers = 0;
	int listed = 0;
	int above = 0;
	bool readable = true; // false: a list did not walk as an MSVC std::list (counts are partial)
};
VfxCensus CountVfx(const game::BattleSystem& s, std::int32_t hi);

class LabProbe final : public netplay::BattleGame {
public:
	static constexpr int kMaxDepth = 8;
	struct Depth {
		std::uint64_t checks = 0, frames = 0;
	};

	LabProbe(battle::GameBattle& game, LabClock& clock, netplay::LogSink log, bool x1);

	// A battle on `system` is bound (GameBattle::Bind succeeded): counts start over.
	void Begin(void* system, const game::BattleAddresses& addresses);
	const std::array<Depth, kMaxDepth + 1>& Depths() const { return depths_; }
	std::uint64_t Loads() const { return loads_; }
	VfxCensus Census(std::int32_t hi) const;
	// The key of the live save before the newest one (a round restart's check: once the clock is back at 0 it must no
	// longer be held).
	game::FrameKey PreviousLiveKey() const { return liveKeys_[0]; }

	// netplay::BattleGame
	std::string_view BuildId() const override { return game_.BuildId(); }
	bool PrepareSlots(int slots, std::string* why) override { return game_.PrepareSlots(slots, why); }
	bool Save(int slot, int frame) override;
	bool Load(int slot) override;
	void Advance(const netplay::FrameInputs& inputs, netplay::FramePass pass) override;
	bool InputsIgnored() const override { return game_.InputsIgnored(); }
	std::uint64_t HashSlot(int slot, netplay::HashScope scope) const override { return game_.HashSlot(slot, scope); }
	void AfterFrame() override { game_.AfterFrame(); }
	const char* StateFailure() const override { return game_.StateFailure(); }
	void KeepImage(int slot, int tag) override { game_.KeepImage(slot, tag); }
	std::string DescribeDifference(int tagA, int tagB) const override { return game_.DescribeDifference(tagA, tagB); }

private:
	game::BattleSystem View() const { return game::BattleSystem(system_, *addresses_); }
	void EndCheck();

	battle::GameBattle& game_;
	LabClock& clock_;
	netplay::LogSink log_;
	bool x1_;
	void* system_ = nullptr;
	const game::BattleAddresses* addresses_ = nullptr;
	std::array<Depth, kMaxDepth + 1> depths_{};
	std::uint64_t loads_ = 0;
	int replaying_ = -1; // frames replayed since the last load; -1 outside a check
	std::array<game::FrameKey, 2> liveKeys_{}; // the last two live saves' keys, newest last
	unsigned danglingLogged_ = 0;
	bool unreadableLogged_ = false;
};

} // namespace sfxt::lab
