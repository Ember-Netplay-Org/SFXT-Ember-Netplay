// SFXT_PRESENT_PROBE: what the player sees across a rollback (PresentProbe.hxx).
#include "lab/PresentProbe.hxx"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>
#include <utility>

#include "battle/GameBattle.hxx"
#include "game/battle/EffectBuild.hxx"
#include "game/battle/EffectState.hxx"
#include "game/battle/EvaOwners.hxx"
#include "game/battle/MementoStore.hxx"
#include "lab/EffectPoolWindows.hxx"
#include "lab/PresentLook.hxx"
#include "lab/ViewDump.hxx"

namespace sfxt::lab {
namespace {

constexpr std::size_t kRing = 32;         // first plays kept, by frame (GGPO goes back at most 8 + the delay)
constexpr unsigned kViolationLines = 40;  // of each kind, per battle
constexpr unsigned kRollbackLines = 4000; // per battle (a delay-0 match has a few hundred)

// The probe's own concern is the timeline: which frame each present shows, and each rollback from the first frame it
// touched to the present after its replay. What a frame looked like and how a replay corrected it (PresentLook), the
// effect pool's windows (EffectPoolWindows) and the camera dump (ViewDump) are composed in.
class PresentProbe;
// The probe the Present hook reports to (Presented): the one alive, if any.
PresentProbe* s_probe = nullptr;

class PresentProbe final : public battle::SaveWatch {
public:
	PresentProbe(battle::GameBattle& game, battle::SaveWatch* inner, netplay::LogSink log, std::filesystem::path viewDumps)
		: game_(game), inner_(inner), log_(std::move(log)), view_(std::move(viewDumps)) {
		s_probe = this;
	}
	~PresentProbe() override {
		if (s_probe == this) s_probe = nullptr;
	}
	PresentProbe(const PresentProbe&) = delete;
	PresentProbe& operator=(const PresentProbe&) = delete;

	void Begin(unsigned battle, const netplay::Seat& seat) override {
		if (inner_) inner_->Begin(battle, seat);
		const game::BattleSystem s = game_.View();
		evaManager_ = game::EffectBuildFor(s.Addresses(), game::MainImage()).evaManager;
		for (Look& look : ring_) look.frame = -1;
		newestLive_ = held_ = heldClock_ = lastShown_ = -1;
		replaying_ = false;
		pending_ = {};
		counts_ = {};
		corrections_.Reset();
		effects_.Begin();
		view_.Begin(battle);
		active_ = true;
		netplay::Logf(log_, "present: probe on for session %u, this copy %s%s", battle, netplay::Label(seat).c_str(),
		              view_.On() ? "; the view director dumped each present" : "");
	}

	void Fed(const netplay::FrameInputs& inputs) override {
		if (inner_) inner_->Fed(inputs);
	}

	void Saved(int slot, int frame) override {
		if (inner_) inner_->Saved(slot, frame);
		if (!active_ || !game_.Bound()) return;
		ReadLook(game_.View(), game_.SavedKey(slot), frame, LiveEffects(), scratch_);
		if (view_.On()) view_.Held(scratch_.parts[kCamera].memento);
		held_ = frame;
		heldClock_ = scratch_.clock;
		if (frame > newestLive_) {
			replaying_ = false;
			newestLive_ = frame;
			effects_.Note(scratch_.evaLive, counts_.rollbacks, log_);
			std::swap(ring_[static_cast<std::size_t>(frame) % kRing], scratch_);
			return;
		}
		if (!replaying_) {
			replaying_ = true;
			if (!pending_.open) pending_ = {true, lastShown_, newestLive_, frame - 1, 0, 0, std::string()};
			pending_.loaded = std::min(pending_.loaded, frame - 1);
			++pending_.loads;
		}
		++pending_.replayed;
		// The replay reaches the newest frame played: its first play (predicted; shown only when the rollback came after
		// its present) against the frame the player is shown next.
		if (frame == newestLive_) {
			const Look& was = ring_[static_cast<std::size_t>(frame) % kRing];
			pending_.correction = was.frame == frame ? corrections_.Compare(was, scratch_) : "no first play kept";
			replaying_ = false;
			// What a later rollback to the same frame corrects is this replay's picture, not the first play's.
			std::swap(ring_[static_cast<std::size_t>(frame) % kRing], scratch_);
		}
	}

	void End() override {
		if (inner_) inner_->End();
		if (!active_) return;
		active_ = false;
		view_.End();
		const Counts& c = counts_;
		netplay::Logf(log_,
		              "present: battle: %u presents, %u rollbacks (depths 1:%u 2:%u 3:%u 4:%u 5-6:%u 7-8:%u 9+:%u), shown frame went back %u, "
		              "shown mid-replay %u, state clock off %u, frame shown twice %u, skipped %u",
		              c.presents, c.rollbacks, c.depths[0], c.depths[1], c.depths[2], c.depths[3], c.depths[4], c.depths[5], c.depths[6],
		              c.wentBack, c.midReplay, c.clockOff, c.repeats, c.skips);
		corrections_.LogBattle(log_, c.orphansMost);
		effects_.LogBattle(log_, c.rollbacks);
	}

	devgrab::FrameTag Present(std::uint32_t present) {
		if (!active_ || held_ < 0 || !game_.Bound()) return {present, -1, -1};
		Counts& c = counts_;
		++c.presents;
		const int shown = held_;
		const int clock = game_.View().SpawnClock();
		if (replaying_ && c.midReplay++ < kViolationLines)
			netplay::Logf(log_, "present: shown mid-replay: present %u shows frame %d, the replay is to reach %d", present, shown, newestLive_);
		if (shown < lastShown_ && c.wentBack++ < kViolationLines)
			netplay::Logf(log_, "present: the shown frame went back: present %u shows frame %d after frame %d", present, shown, lastShown_);
		if (clock >= 0 && clock != heldClock_ && c.clockOff++ < kViolationLines)
			netplay::Logf(log_, "present: the state's clock at present %u is %d, frame %d saved it at %d", present, clock, shown, heldClock_);
		if (lastShown_ >= 0 && shown == lastShown_ && c.repeats++ < kViolationLines)
			netplay::Logf(log_, "present: frame %d shown again at present %u", shown, present);
		if (lastShown_ >= 0 && shown > lastShown_ + 1) ++c.skips;
		if (pending_.open && !replaying_) LogRollback(present, shown);
		if (view_.On()) view_.Present(game_.View(), present, shown);
		lastShown_ = shown;
		return {present, shown, clock};
	}

private:
	struct Pending {
		bool open = false;
		int shownBefore = -1, target = -1, loaded = -1, replayed = 0, loads = 0;
		std::string correction;
	};
	struct Counts {
		unsigned presents = 0, rollbacks = 0, wentBack = 0, midReplay = 0, clockOff = 0, repeats = 0, skips = 0;
		std::array<unsigned, 7> depths{};
		int orphansMost = 0;
	};

	// The Eva manager's live-effect count (its live list's sentinel count).
	std::uint32_t LiveEffects() const {
		if (!evaManager_) return 0;
		const auto* list = reinterpret_cast<const game::eva::ListHeader*>(static_cast<std::uintptr_t>(evaManager_ + game::eva::kLiveList));
		return list->count;
	}

	void LogRollback(std::uint32_t present, int shownAfter) {
		Counts& c = counts_;
		++c.rollbacks;
		const int depth = pending_.target - pending_.loaded;
		const std::size_t bucket = depth <= 4 ? static_cast<std::size_t>(std::max(depth, 1) - 1) : depth <= 6 ? 4 : depth <= 8 ? 5 : 6;
		++c.depths[bucket];
		int orphans = -1, live = -1;
		if (evaManager_) {
			const game::EvaOwnership eva = game::AuditEvaOwners(game_.View(), evaManager_, game_.Effects().Pools());
			orphans = eva.orphans, live = eva.live;
			c.orphansMost = std::max(c.orphansMost, orphans);
		}
		if (c.rollbacks <= kRollbackLines)
			netplay::Logf(log_, "rollback: present %u: shown %d -> loaded %d, replayed %d to %d%s, shown after %d; correction at frame %d (%s):%s; now live %d, orphans %d",
			              present, pending_.shownBefore, pending_.loaded, pending_.replayed, pending_.target, pending_.loads > 1 ? " (several loads)" : "",
			              shownAfter, pending_.target, pending_.target <= pending_.shownBefore ? "it was shown" : "never shown",
			              pending_.correction.empty() ? " none compared" : pending_.correction.c_str(), live, orphans);
		pending_ = {};
	}

	battle::GameBattle& game_;
	battle::SaveWatch* inner_;
	netplay::LogSink log_;
	ViewDump view_;
	CorrectionTally corrections_;
	EffectPoolWindows effects_;
	game::GameAddress evaManager_ = 0;
	bool active_ = false;
	std::array<Look, kRing> ring_{};
	Look scratch_;
	int newestLive_ = -1, held_ = -1, heldClock_ = -1, lastShown_ = -1;
	bool replaying_ = false;
	Pending pending_;
	Counts counts_;
};

std::uint32_t s_presents = 0;
int s_labFrame = -1;

} // namespace

std::unique_ptr<battle::SaveWatch> MakePresentProbe(battle::GameBattle& game, battle::SaveWatch* inner, int level,
                                                    std::filesystem::path dataDir, netplay::LogSink log) {
	if (level <= 0) return nullptr;
	return std::make_unique<PresentProbe>(game, inner, std::move(log), level >= 2 ? std::move(dataDir) : std::filesystem::path());
}

void NoteLabFrame(int frame) {
	s_labFrame = frame;
}

devgrab::FrameTag Presented() {
	++s_presents;
	return s_probe ? s_probe->Present(s_presents) : devgrab::FrameTag{s_presents, s_labFrame, -1};
}

} // namespace sfxt::lab
