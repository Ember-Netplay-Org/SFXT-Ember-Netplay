// The coverage line in a room's netplay match (NetplayCoverage.hxx).
#include "lab/NetplayCoverage.hxx"

#include "battle/GameBattle.hxx"
#include "battle/SaveWatch.hxx"
#include "lab/Coverage.hxx"

#include <climits>
#include <cstdint>
#include <utility>

namespace sfxt::lab {

namespace {

// The scene machine's request: Battle::Flow (System +0x24) at +0x74, as SyncTestLab reads it.
constexpr std::size_t kRequest = 0x74;

class CoverageWatch final : public battle::SaveWatch {
public:
	CoverageWatch(battle::GameBattle& game, battle::SaveWatch* inner, netplay::LogSink log)
		: game_(game), inner_(inner), coverage_(std::move(log)) {
		game_.SetSignalWatch(&coverage_); // the stage's posts on live frames: each counts once
	}

	void Begin(unsigned battle, int localSide) override {
		battle_ = battle;
		newest_ = INT_MIN;
		coverage_.Begin();
		if (inner_) inner_->Begin(battle, localSide);
	}
	void Fed(const netplay::FrameInputs& inputs) override {
		if (inner_) inner_->Fed(inputs);
	}
	void Saved(int slot, int frame) override {
		if (frame > newest_ && game_.Bound()) {
			newest_ = frame;
			coverage_.At(frame);
			if (const std::uint8_t* machine = game_.View().FlowMachine()) coverage_.Request(machine + kRequest, game_.View());
			coverage_.Live(game_.View(), game_.Hud(), !game_.InputsIgnored());
		}
		if (inner_) inner_->Saved(slot, frame);
	}
	void End() override {
		if (game_.Bound()) coverage_.End(battle_, game_.View(), std::nullopt); // the room match's result is the session's line
		if (inner_) inner_->End();
	}

private:
	battle::GameBattle& game_;
	battle::SaveWatch* inner_;
	Coverage coverage_;
	unsigned battle_ = 0;
	int newest_ = INT_MIN;
};

} // namespace

std::unique_ptr<battle::SaveWatch> MakeNetplayCoverage(battle::GameBattle& game, battle::SaveWatch* inner, netplay::LogSink log) {
	return std::make_unique<CoverageWatch>(game, inner, std::move(log));
}

} // namespace sfxt::lab
