#pragma once

// The BattleGame a netplay battle's session drives (battle/NetplayBattle): GameBattle, every call passed on unchanged,
// with a developer's SaveWatch told the inputs each frame is fed and each save the session makes (lab builds: the
// reference record of lab/FrameRecord for a room's match, SFXT_LAB_FRAMES, so two copies' saves can be compared part by
// part with tools/refdiff.py). With no watch it is GameBattle. Game thread only.

#include "battle/GameBattle.hxx"
#include "netplay/BattleGame.hxx"

namespace sfxt::battle {

// A developer's view of a netplay battle's saves. Begin before the battle's first save, End after its last.
class SaveWatch {
public:
	virtual ~SaveWatch() = default;
	virtual void Begin(unsigned battle, int localSide) = 0;
	virtual void Fed(const netplay::FrameInputs& inputs) = 0;
	virtual void Saved(int slot, int frame) = 0;
	virtual void End() = 0;
};

class SessionGame final : public netplay::BattleGame {
public:
	explicit SessionGame(GameBattle& game) : game_(game) {}

	void SetWatch(SaveWatch* watch) { watch_ = watch; }
	SaveWatch* Watch() const { return watch_; }

	std::string_view BuildId() const override { return game_.BuildId(); }
	bool PrepareSlots(int slots, std::string* why) override { return game_.PrepareSlots(slots, why); }
	bool Save(int slot, int frame) override {
		const bool saved = game_.Save(slot, frame);
		if (saved && watch_) watch_->Saved(slot, frame);
		return saved;
	}
	bool Load(int slot) override { return game_.Load(slot); }
	void Advance(const netplay::FrameInputs& inputs, netplay::FramePass pass) override {
		if (watch_) watch_->Fed(inputs);
		game_.Advance(inputs, pass);
	}
	bool InputsIgnored() const override { return game_.InputsIgnored(); }
	std::uint64_t HashSlot(int slot, netplay::HashScope scope) const override { return game_.HashSlot(slot, scope); }
	void AfterFrame() override { game_.AfterFrame(); }
	const char* StateFailure() const override { return game_.StateFailure(); }
	void KeepImage(int slot, int tag) override { game_.KeepImage(slot, tag); }
	std::string DescribeDifference(int tagA, int tagB) const override { return game_.DescribeDifference(tagA, tagB); }

private:
	GameBattle& game_;
	SaveWatch* watch_ = nullptr;
};

} // namespace sfxt::battle
