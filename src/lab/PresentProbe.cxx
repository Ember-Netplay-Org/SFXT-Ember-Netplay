// SFXT_PRESENT_PROBE: what the player sees across a rollback (PresentProbe.hxx).
#include "lab/PresentProbe.hxx"

#include <windows.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "battle/SessionGame.hxx"
#include "game/battle/EffectBuild.hxx"
#include "game/battle/EffectState.hxx"
#include "game/battle/EvaOwners.hxx"
#include "game/battle/MementoStore.hxx"

namespace sfxt::lab {
namespace {

constexpr std::size_t kRing = 32;              // first plays kept, by frame (GGPO goes back at most 8 + the delay)
constexpr unsigned kViolationLines = 40;       // of each kind, per battle
constexpr unsigned kRollbackLines = 4000;      // per battle (a delay-0 match has a few hundred)
constexpr std::size_t kActorPosition = 0x60;   // XG::SFTK::Actor's position, x y z (FRaccie's projectile log)
constexpr std::size_t kPoseBegin = 0x130, kPoseEnd = 0x1A30; // the fighter memento's pose (HashMasks' kFighterPose)
constexpr float kPlainFloat = 1.0e6f;          // larger magnitudes are pointers or flags read as floats
constexpr std::size_t kViewBytes = 0x800;      // the view director's object as SFXT_PRESENT_PROBE=2 dumps it each present

// The bytes from `at` that are committed and readable, at most `size`.
std::size_t Readable(const void* at, std::size_t size) {
	MEMORY_BASIC_INFORMATION region{};
	if (!VirtualQuery(at, &region, sizeof region) || region.State != MEM_COMMIT || (region.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return 0;
	const auto end = static_cast<const std::uint8_t*>(region.BaseAddress) + region.RegionSize;
	return std::min<std::size_t>(size, static_cast<std::size_t>(end - static_cast<const std::uint8_t*>(at)));
}

// The objects a correction is measured on: the fighters in map order, the camera, the timer.
enum Part : std::size_t { kFighter0, kFighter1, kFighter2, kFighter3, kCamera, kTimer, kParts };
const char* PartName(std::size_t part) {
	static const char* const names[kParts] = {"fighter #0", "fighter #1", "fighter #2", "fighter #3", "camera", "timer"};
	return names[part];
}

struct PartLook {
	bool seen = false;
	std::array<float, 3> position{};
	std::vector<std::uint8_t> memento;
};

// The state a frame's save left, as far as the player can see it.
struct Look {
	int frame = -1;
	int clock = -1;
	std::uint32_t evaLive = 0;
	std::array<PartLook, kParts> parts;
};

// How one memento changed between two looks: the words that differ outside [maskBegin, maskEnd), the largest change of
// a plain float among them and where; the largest plain-float change inside the mask.
struct MementoChange {
	std::size_t words = 0, at = 0;
	float largest = 0, maskedLargest = 0;
};

MementoChange Compare(std::span<const std::uint8_t> a, std::span<const std::uint8_t> b, std::size_t maskBegin, std::size_t maskEnd) {
	MementoChange c;
	const std::size_t n = std::min(a.size(), b.size()) / 4 * 4;
	for (std::size_t at = 0; at < n; at += 4) {
		if (std::memcmp(&a[at], &b[at], 4) == 0) continue;
		float x, y;
		std::memcpy(&x, &a[at], 4);
		std::memcpy(&y, &b[at], 4);
		const bool plain = std::isfinite(x) && std::isfinite(y) && std::fabs(x) < kPlainFloat && std::fabs(y) < kPlainFloat;
		const float d = plain ? std::fabs(x - y) : 0.0f;
		if (at >= maskBegin && at < maskEnd) {
			c.maskedLargest = std::max(c.maskedLargest, d);
			continue;
		}
		if (c.words++ == 0 || d > c.largest) c.at = at;
		c.largest = std::max(c.largest, d);
	}
	return c;
}

void Append(std::string& out, const char* format, ...) {
	char text[256];
	va_list args;
	va_start(args, format);
	std::vsnprintf(text, sizeof text, format, args);
	va_end(args);
	out += text;
}

class PresentProbe final : public battle::SaveWatch {
public:
	PresentProbe(battle::GameBattle& game, battle::SaveWatch* inner, netplay::LogSink log, std::filesystem::path viewDumps)
		: game_(game), inner_(inner), log_(std::move(log)), viewDumps_(std::move(viewDumps)) {}

	void Begin(unsigned battle, int localSide) override {
		if (inner_) inner_->Begin(battle, localSide);
		const game::BattleSystem s = game_.View();
		evaManager_ = game::EffectBuildFor(s.Addresses(), game::MainImage()).evaManager;
		for (Look& look : ring_) look.frame = -1;
		newestLive_ = held_ = heldClock_ = lastShown_ = -1;
		replaying_ = false;
		pending_ = {};
		counts_ = {};
		windowEffects_ = battleEffects_ = {};
		active_ = true;
		viewDump_.clear();
		battle_ = battle;
		netplay::Logf(log_, "present: probe on for session %u, this copy P%d%s", battle, localSide + 1,
		              viewDumps_.empty() ? "" : "; the view director dumped each present");
	}

	void Fed(const netplay::FrameInputs& inputs) override {
		if (inner_) inner_->Fed(inputs);
	}

	void Saved(int slot, int frame) override {
		if (inner_) inner_->Saved(slot, frame);
		if (!active_ || !game_.Bound()) return;
		const game::BattleSystem s = game_.View();
		Read(s, game_.SavedKey(slot), frame, scratch_);
		if (!viewDumps_.empty()) heldCamera_ = scratch_.parts[kCamera].memento;
		held_ = frame;
		heldClock_ = scratch_.clock;
		if (frame > newestLive_) {
			replaying_ = false;
			newestLive_ = frame;
			NoteEffects(scratch_.evaLive);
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
			pending_.correction = Correction(frame, scratch_);
			replaying_ = false;
			// What a later rollback to the same frame corrects is this replay's picture, not the first play's.
			std::swap(ring_[static_cast<std::size_t>(frame) % kRing], scratch_);
		}
	}

	void End() override {
		if (inner_) inner_->End();
		if (!active_) return;
		active_ = false;
		WriteViewDump();
		const Counts& c = counts_;
		netplay::Logf(log_,
		              "present: battle: %u presents, %u rollbacks (depths 1:%u 2:%u 3:%u 4:%u 5-6:%u 7-8:%u 9+:%u), shown frame went back %u, "
		              "shown mid-replay %u, state clock off %u, frame shown twice %u, skipped %u",
		              c.presents, c.rollbacks, c.depths[0], c.depths[1], c.depths[2], c.depths[3], c.depths[4], c.depths[5], c.depths[6],
		              c.wentBack, c.midReplay, c.clockOff, c.repeats, c.skips);
		netplay::Logf(log_,
		              "present: corrections: %u compared; fighters moved in %u (largest %.3f), poses changed in %u (largest %.3f), camera changed "
		              "in %u (largest %.3f), timer in %u; live effects differ in %u (more after the replay %u, fewer %u), orphans at most %d",
		              c.compared, c.fighterMoved, c.fighterLargest, c.poseChanged, c.poseLargest, c.cameraChanged, c.cameraLargest, c.timerChanged,
		              c.evaDiffers, c.evaMore, c.evaFewer, c.orphansMost);
		LogEffects("battle", battleEffects_);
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
		if (!viewDumps_.empty()) DumpView(present, shown);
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
		unsigned compared = 0, fighterMoved = 0, poseChanged = 0, cameraChanged = 0, timerChanged = 0;
		unsigned evaDiffers = 0, evaMore = 0, evaFewer = 0;
		float fighterLargest = 0, poseLargest = 0, cameraLargest = 0;
		int orphansMost = 0;
	};
	// The live Eva effects at each first play's save (the pool holds 256; a full pool refuses new sparks).
	struct EffectWindow {
		unsigned saves = 0, nearFull = 0, peak = 0, rollbacksAtStart = 0;
		double sum = 0;
	};
	static constexpr unsigned kEffectWindowFrames = 900;
	static constexpr unsigned kNearFull = 250;

	void NoteEffects(std::uint32_t live) {
		lastLive_ = live;
		for (EffectWindow* w : {&windowEffects_, &battleEffects_}) {
			++w->saves;
			w->sum += live;
			w->peak = std::max(w->peak, static_cast<unsigned>(live));
			w->nearFull += live >= kNearFull;
		}
		if (windowEffects_.saves >= kEffectWindowFrames) {
			LogEffects("15 s", windowEffects_);
			windowEffects_ = {};
			windowEffects_.rollbacksAtStart = counts_.rollbacks;
		}
	}
	void LogEffects(const char* when, const EffectWindow& w) const {
		netplay::Logf(log_, "present: effects %s: live now %u, peak %u, mean %.1f, saves at %u+ %u of %u; rollbacks %u", when,
		              static_cast<unsigned>(lastLive_), w.peak, w.saves ? w.sum / w.saves : 0.0, kNearFull, w.nearFull, w.saves,
		              counts_.rollbacks - w.rollbacksAtStart);
	}

	// The look of the state just saved under `key`.
	void Read(const game::BattleSystem& s, game::FrameKey key, int frame, Look& look) const {
		look.frame = frame;
		look.clock = s.SpawnClock();
		look.evaLive = LiveEffects();
		for (PartLook& part : look.parts) part.seen = false;
		std::size_t fighter = kFighter0;
		const game::BattleAddresses& a = s.Addresses();
		game::ForEachRecorded(s, key, [&](const game::RecordedEntry& e) {
			if (e.status != game::Recorded::Entry) return;
			std::size_t part = kParts;
			if (s.Is(e.object, a.objects.charaActor)) {
				if (fighter > kFighter3) return;
				part = fighter++;
			} else if (s.Is(e.object, a.objects.viewDirector)) part = kCamera;
			else if (s.Is(e.object, a.objects.timeDirector)) part = kTimer;
			else return;
			PartLook& p = look.parts[part];
			p.seen = true;
			p.memento.assign(e.memento.begin(), e.memento.end());
			std::memcpy(p.position.data(), static_cast<const std::uint8_t*>(e.object) + kActorPosition, sizeof p.position);
		});
	}

	// The frame the player saw (its first play) against the same frame after the replay.
	std::string Correction(int frame, const Look& now) {
		const Look& was = ring_[static_cast<std::size_t>(frame) % kRing];
		if (was.frame != frame) return "no first play kept";
		Counts& c = counts_;
		++c.compared;
		std::string out;
		bool moved = false, posed = false;
		for (std::size_t part = 0; part < kParts; ++part) {
			const PartLook& a = was.parts[part];
			const PartLook& b = now.parts[part];
			if (!a.seen || !b.seen) continue;
			const bool fighter = part <= kFighter3;
			const MementoChange m = Compare(a.memento, b.memento, fighter ? kPoseBegin : 0, fighter ? kPoseEnd : 0);
			float shift = 0;
			if (fighter)
				for (std::size_t i = 0; i < 2; ++i) shift = std::max(shift, std::fabs(a.position[i] - b.position[i]));
			if (!m.words && m.maskedLargest == 0 && shift == 0) continue;
			Append(out, " %s", PartName(part));
			if (fighter) {
				Append(out, " moved %.3f (x %.2f->%.2f y %.2f->%.2f)", shift, a.position[0], b.position[0], a.position[1], b.position[1]);
				Append(out, " pose %.3f", m.maskedLargest);
				moved |= shift > 0;
				posed |= m.maskedLargest > 0;
				c.fighterLargest = std::max(c.fighterLargest, shift);
				c.poseLargest = std::max(c.poseLargest, m.maskedLargest);
			}
			Append(out, " %zu words (largest %.3f at +0x%zX);", m.words, m.largest, m.at);
			if (part == kCamera && m.words) ++c.cameraChanged, c.cameraLargest = std::max(c.cameraLargest, m.largest);
			if (part == kTimer && m.words) ++c.timerChanged;
		}
		c.fighterMoved += moved;
		c.poseChanged += posed;
		if (was.evaLive != now.evaLive) {
			++c.evaDiffers;
			(now.evaLive > was.evaLive ? c.evaMore : c.evaFewer) += 1;
		}
		Append(out, " live effects %u->%u", was.evaLive, now.evaLive);
		return out;
	}

	// One record per present, kept in memory until the battle ends (no disk write on the present path): the shown frame,
	// the present, the byte counts of the director's memento (as the shown frame's save recorded it) and of its object,
	// then those bytes.
	void DumpView(std::uint32_t present, int shown) {
		const game::BattleSystem s = game_.View();
		const void* view = s.Find(s.Addresses().objects.viewDirector);
		const std::uint32_t size = view ? static_cast<std::uint32_t>(Readable(view, kViewBytes)) : 0;
		const std::uint32_t header[4] = {static_cast<std::uint32_t>(shown), present, static_cast<std::uint32_t>(heldCamera_.size()), size};
		const auto* bytes = reinterpret_cast<const std::uint8_t*>(header);
		viewDump_.insert(viewDump_.end(), bytes, bytes + sizeof header);
		viewDump_.insert(viewDump_.end(), heldCamera_.begin(), heldCamera_.end());
		if (size) viewDump_.insert(viewDump_.end(), static_cast<const std::uint8_t*>(view), static_cast<const std::uint8_t*>(view) + size);
	}

	void WriteViewDump() {
		if (viewDumps_.empty() || viewDump_.empty()) return;
		std::ofstream out(viewDumps_ / ("view-" + std::to_string(battle_) + ".bin"), std::ios::binary);
		out.write(reinterpret_cast<const char*>(viewDump_.data()), static_cast<std::streamsize>(viewDump_.size()));
		viewDump_.clear();
	}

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
	std::filesystem::path viewDumps_; // empty: no view dump
	std::vector<std::uint8_t> viewDump_; // this battle's view records (SFXT_PRESENT_PROBE=2)
	unsigned battle_ = 0;
	std::vector<std::uint8_t> heldCamera_; // the view director's memento of the newest save (the frame held)
	game::GameAddress evaManager_ = 0;
	bool active_ = false;
	std::array<Look, kRing> ring_{};
	Look scratch_;
	int newestLive_ = -1, held_ = -1, heldClock_ = -1, lastShown_ = -1;
	bool replaying_ = false;
	Pending pending_;
	Counts counts_;
	EffectWindow windowEffects_, battleEffects_;
	std::uint32_t lastLive_ = 0;
};

PresentProbe* s_probe = nullptr;
std::uint32_t s_presents = 0;

} // namespace

battle::SaveWatch* PresentProbeFromSwitch(battle::GameBattle& game, battle::SaveWatch* inner, std::filesystem::path dataDir,
                                          netplay::LogSink log) {
	if (!PresentProbeRequested()) return inner;
	const int level = std::atoi(std::getenv("SFXT_PRESENT_PROBE"));
	static PresentProbe probe(game, inner, std::move(log), level >= 2 ? std::move(dataDir) : std::filesystem::path());
	s_probe = &probe;
	return &probe;
}

bool PresentProbeRequested() {
	static const bool on = [] {
		const char* value = std::getenv("SFXT_PRESENT_PROBE");
		return value && std::atoi(value) > 0;
	}();
	return on;
}

devgrab::FrameTag Presented() {
	++s_presents;
	return s_probe ? s_probe->Present(s_presents) : devgrab::FrameTag{s_presents, -1, -1};
}

} // namespace sfxt::lab
