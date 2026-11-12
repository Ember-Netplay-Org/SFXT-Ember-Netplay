// Slow battle frames (HITCH): which part of one took the time. M3's loss-2 cell had 479 ms and 515 ms frames on DEV
// with no line saying why, so each battle frame is split into parts with cheap timers, and a frame over a threshold
// is logged with them (`hitch:` lines, BUILD_PLAN I10).
//
// A frame runs from the start of one battle System::Update to the start of the next: the update itself (the sim, the
// netplay around it) and what the game does before the next one (the overlay, Present, the frame limiter). Each part
// counts only its own time: a part entered inside another (a resim inside ggpo_idle, a log line inside the save) is
// taken out of the outer one. What no part covers is the update's rest and the rest between updates.
//
// Header-only and plain, so it is unit-tested without the game; Hitch.cxx binds it to the game thread and the clock.
// The timers only add and subtract integer ticks: nothing here touches the x87 or SSE state a simulated frame runs in.
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <string>
#include <utility>

namespace sfxt::net {

enum class FramePart : uint8_t {
	// inside the battle's System::Update
	Sim,       // the game's own update on live input
	Resim,     // the same, replaying frames after a rollback
	Save,      // GGPO's save callback: the mementos, the extras, the sums
	Load,      // GGPO's load callback: the restore
	GgpoIdle,  // ggpo_idle: GGPO's socket poll, sends and timers
	GgpoInput, // add_local_input, synchronize_input, advance_frame
	Sound,     // the sound sync after a frame
	Link,      // EmberNet (xlive's room lines and members) and the bridge's stdin
	Log,       // the sidecar's Log on the game thread
	Dump,      // state dumps (SFXT_STATE_DUMP)
	// between two updates
	Overlay, // the sidecar's overlay, drawn in Present
	Present, // D3D9 Present (the driver)
	Limiter, // the game's frame limiter (FrameEnd, the pacing shift included)
	Count
};
constexpr size_t kFrameParts = static_cast<size_t>(FramePart::Count);

inline const char* FramePartName(FramePart part) {
	static constexpr const char* kNames[kFrameParts] = {"sim",  "resim", "save", "load",    "ggpo-idle", "ggpo-input", "sound",
	                                                    "link", "log",   "dump", "overlay", "present",   "limiter"};
	return kNames[static_cast<size_t>(part)];
}

// One battle frame, in milliseconds.
struct FrameSample {
	double updateMs = 0; // the System::Update
	double frameMs = 0;  // from its start to the next update's start
	std::array<double, kFrameParts> partMs{};
	double updateRestMs = 0, betweenRestMs = 0; // what no part covers, inside the update and after it
	int resimFrames = 0;
	int battle = 0;   // the online battle's number (0: none)
	int frame = -1;   // the GGPO frame the update ended on (-1: none)
	int update = 0;   // the System's updates so far, this one included
	const char* scene = nullptr; // the battle flow scene's class (RTTI name) as the update ended

	// The part, or rest, that took the most.
	std::pair<const char*, double> Mostly() const {
		std::pair<const char*, double> top{"update-rest", updateRestMs};
		if (betweenRestMs > top.second) top = {"between-rest", betweenRestMs};
		for (size_t i = 0; i < kFrameParts; ++i)
			if (partMs[i] > top.second) top = {FramePartName(static_cast<FramePart>(i)), partMs[i]};
		return top;
	}
};

class FrameProfile {
public:
	using Ticks = int64_t;

	explicit FrameProfile(double ticksPerMs) : ticksPerMs_(ticksPerMs > 0 ? ticksPerMs : 1) {}

	// A battle System's update starts. The frame before it (the last update's start up to now) comes back once it is
	// whole: the same System, an update that ended. A new System starts over with no frame before it.
	std::optional<FrameSample> UpdateBegin(Ticks now, const void* system) {
		Split(now);
		std::optional<FrameSample> done;
		if (system == system_ && updateEnded_) done = Close(now);
		else if (system != system_) updates_ = 0;
		system_ = system;
		Clear();
		start_ = now;
		inUpdate_ = true;
		++updates_;
		return done;
	}

	// The update ends: what follows is between updates. battle, frame and scene tag the frame for its line.
	void UpdateEnd(Ticks now, int battle, int frame, const char* scene) {
		Split(now);
		end_ = now;
		inUpdate_ = false;
		updateEnded_ = true;
		battle_ = battle;
		frame_ = frame;
		scene_ = scene;
	}

	void Enter(FramePart part, Ticks now) {
		if (depth_ == kMaxDepth) {
			++overflow_; // deeper than any real nesting: counted as the outer part's
			return;
		}
		stack_[depth_++] = {part, now, 0};
	}

	void Leave(Ticks now) {
		if (overflow_) {
			--overflow_;
			return;
		}
		if (!depth_) return;
		const Open open = stack_[--depth_];
		const Ticks span = now - open.since;
		Credit(open.part, span - open.inner);
		if (depth_) stack_[depth_ - 1].inner += span;
	}

	// One frame replayed after a rollback.
	void Resimulated() { ++resims_; }

private:
	struct Open {
		FramePart part;
		Ticks since; // entered, or the last split
		Ticks inner; // the time of the parts entered inside it since then
	};
	static constexpr int kMaxDepth = 16;

	void Credit(FramePart part, Ticks ticks) {
		(inUpdate_ ? insideTicks_ : betweenTicks_)[static_cast<size_t>(part)] += ticks;
	}

	// A part still open where the update starts or ends: its time so far goes to the side it ran on, and it goes on
	// from now on the other side.
	void Split(Ticks now) {
		Ticks openChild = 0; // the span so far of the part open inside this one
		for (int i = depth_ - 1; i >= 0; --i) {
			const Ticks span = now - stack_[i].since;
			Credit(stack_[i].part, span - stack_[i].inner - openChild);
			openChild = span;
			stack_[i].since = now;
			stack_[i].inner = 0;
		}
	}

	FrameSample Close(Ticks now) const {
		FrameSample s;
		const auto ms = [this](Ticks t) { return static_cast<double>(t) / ticksPerMs_; };
		s.updateMs = ms(end_ - start_);
		s.frameMs = ms(now - start_);
		Ticks inside = 0, between = 0;
		for (size_t i = 0; i < kFrameParts; ++i) {
			s.partMs[i] = ms(insideTicks_[i] + betweenTicks_[i]);
			inside += insideTicks_[i];
			between += betweenTicks_[i];
		}
		s.updateRestMs = (std::max)(0.0, ms(end_ - start_ - inside));
		s.betweenRestMs = (std::max)(0.0, ms(now - end_ - between));
		s.resimFrames = resims_;
		s.battle = battle_;
		s.frame = frame_;
		s.update = updates_;
		s.scene = scene_;
		return s;
	}

	void Clear() {
		insideTicks_ = {};
		betweenTicks_ = {};
		resims_ = 0;
		updateEnded_ = false;
		battle_ = 0;
		frame_ = -1;
		scene_ = nullptr;
	}

	double ticksPerMs_;
	std::array<Open, kMaxDepth> stack_{};
	int depth_ = 0, overflow_ = 0;
	std::array<Ticks, kFrameParts> insideTicks_{}, betweenTicks_{};
	const void* system_ = nullptr;
	Ticks start_ = 0, end_ = 0;
	bool inUpdate_ = false, updateEnded_ = false;
	int resims_ = 0, updates_ = 0, battle_ = 0, frame_ = -1;
	const char* scene_ = nullptr;
};

// The battle's frames in aggregate, always on: one `profile:` line per kWindowFrames updates (and when a battle System
// ends), so a run says what a frame and a rollback cost without a slow frame having to happen. A rollback frame is one
// that replayed frames; its update is the burst a rollback adds to the frame it lands on.
//   profile: battle <b> frames <n> (<r> rolled back, <m> frames replayed): update mean <x> max <y> ms, over 16.7 ms <a>,
//   over 33.3 ms <c>, frame mean <x> max <y> ms, late (frame time) over 20 ms <d>, over 25 ms <e>; per frame: sim .. dump <ms>; between: overlay present limiter <ms>; rollback frames: update mean
//   <x> max <y> ms, <z> ms per replayed frame (resim + its saves), load <w> ms
class FrameStats {
public:
	static constexpr int kWindowFrames = 600;

	void Add(const FrameSample& s) {
		++frames_;
		updateSum_ += s.updateMs;
		updateMax_ = (std::max)(updateMax_, s.updateMs);
		frameSum_ += s.frameMs;
		frameMax_ = (std::max)(frameMax_, s.frameMs);
		if (s.updateMs > 1000.0 / 60) ++over16_;
		if (s.updateMs > 2000.0 / 60) ++over33_;
		if (s.frameMs > 20) ++late20_;
		if (s.frameMs > 25) ++late25_;
		for (size_t i = 0; i < kFrameParts; ++i) partSum_[i] += s.partMs[i];
		if (!battle_) battle_ = s.battle;
		if (s.resimFrames > 0) {
			++rolled_;
			replayed_ += s.resimFrames;
			rollUpdateSum_ += s.updateMs;
			rollUpdateMax_ = (std::max)(rollUpdateMax_, s.updateMs);
			rollResimSum_ += s.partMs[static_cast<size_t>(FramePart::Resim)];
			rollLoadSum_ += s.partMs[static_cast<size_t>(FramePart::Load)];
		}
	}
	bool Due() const { return frames_ >= kWindowFrames; }
	bool Empty() const { return frames_ == 0; }

	std::string Line() const {
		std::string out;
		char b[400];
		const auto add = [&](const char* format, auto... args) {
			std::snprintf(b, sizeof b, format, args...);
			out += b;
		};
		const double n = frames_ > 0 ? frames_ : 1;
		const auto mean = [&](FramePart p) { return partSum_[static_cast<size_t>(p)] / n; };
		add("profile: battle %d frames %d (%d rolled back, %d frames replayed): update mean %.2f max %.1f ms, over 16.7 ms %d, over 33.3 ms %d, frame mean %.2f max %.1f ms, late over 20 ms %d, over 25 ms %d; per frame:",
		    battle_, frames_, rolled_, replayed_, updateSum_ / n, updateMax_, over16_, over33_, frameSum_ / n, frameMax_, late20_, late25_);
		for (FramePart p : {FramePart::Sim, FramePart::Resim, FramePart::Save, FramePart::Load, FramePart::GgpoIdle, FramePart::GgpoInput,
		                    FramePart::Sound, FramePart::Link, FramePart::Log, FramePart::Dump})
			add(" %s %.2f", FramePartName(p), mean(p));
		add("; between:");
		for (FramePart p : {FramePart::Overlay, FramePart::Present, FramePart::Limiter}) add(" %s %.2f", FramePartName(p), mean(p));
		if (rolled_ > 0)
			add("; rollback frames: update mean %.2f max %.1f ms, resim %.2f ms per replayed frame, load %.2f ms", rollUpdateSum_ / rolled_,
			    rollUpdateMax_, replayed_ > 0 ? rollResimSum_ / replayed_ : 0.0, rollLoadSum_ / rolled_);
		return out;
	}

private:
	int frames_ = 0, over16_ = 0, over33_ = 0, late20_ = 0, late25_ = 0, rolled_ = 0, replayed_ = 0, battle_ = 0;
	double updateSum_ = 0, updateMax_ = 0, frameSum_ = 0, frameMax_ = 0;
	double rollUpdateSum_ = 0, rollUpdateMax_ = 0, rollResimSum_ = 0, rollLoadSum_ = 0;
	std::array<double, kFrameParts> partSum_{};
};

// Which slow frames get a line: every one up to kBurst per battle System, then one per kEveryTicks, so a battle that
// runs slow throughout (a machine far too slow, a threshold set low) logs a line every few seconds, not 60 a second.
// The lines left out are counted on the next one.
class HitchGate {
public:
	static constexpr int kBurst = 20;
	explicit HitchGate(int64_t everyTicks) : every_(everyTicks) {}

	void Reset() { *this = HitchGate(every_); }
	bool Allow(int64_t now) {
		if (logged_ < kBurst || now - lastAt_ >= every_) {
			++logged_;
			lastAt_ = now;
			return true;
		}
		++skipped_;
		return false;
	}
	// The slow frames not logged since the last line, then 0.
	int TakeSkipped() { return std::exchange(skipped_, 0); }

private:
	int64_t every_;
	int64_t lastAt_ = 0;
	int logged_ = 0, skipped_ = 0;
};

// SFXT_HITCH_MS: a battle frame or update this long or longer is logged; unset 50 ms (three frames at 60 fps), 0 off.
inline double HitchThresholdMs(const char* env) {
	constexpr double kDefaultMs = 50;
	if (!env || !*env) return kDefaultMs;
	char* end = nullptr;
	const double ms = std::strtod(env, &end);
	return end == env || ms < 0 ? kDefaultMs : ms;
}

inline bool IsHitch(const FrameSample& s, double thresholdMs) {
	return thresholdMs > 0 && (s.updateMs >= thresholdMs || s.frameMs >= thresholdMs);
}

// ".?AVFight@Main@Flow@Battle@@" -> "Fight@Main@Flow@Battle"; "-" for none.
inline std::string ShortClassName(const char* rtti) {
	if (!rtti || !*rtti) return "-";
	std::string name(rtti);
	if (name.rfind(".?AV", 0) == 0 || name.rfind(".?AU", 0) == 0) name.erase(0, 4);
	while (name.size() >= 2 && name.compare(name.size() - 2, 2, "@@") == 0) name.erase(name.size() - 2);
	return name.empty() ? "-" : name;
}

// The I10 line:
//   hitch: battle <b> frame <f> update <k> scene <s>: update <u> ms, frame <t> ms, mostly <part> <ms> ms;
//   update: sim <ms> resim <ms> (<n> frames) save .. dump <ms> rest <ms>; between: overlay <ms> present <ms> limiter <ms> rest <ms>
//   [; <n> more slow frames not logged]
// Each part's figure is its whole frame's (inside and between updates); the rests are what no part covered.
inline std::string HitchLine(const FrameSample& s, int skipped) {
	std::string out;
	char buffer[160];
	const auto add = [&](const char* format, auto... args) {
		std::snprintf(buffer, sizeof buffer, format, args...);
		out += buffer;
	};
	const auto [mostly, mostlyMs] = s.Mostly();
	add("hitch: battle %d frame %d update %d scene %s: update %.1f ms, frame %.1f ms, mostly %s %.1f ms; update:", s.battle, s.frame, s.update,
	    ShortClassName(s.scene).c_str(), s.updateMs, s.frameMs, mostly, mostlyMs);
	const auto part = [&](FramePart p) { return s.partMs[static_cast<size_t>(p)]; };
	for (FramePart p = FramePart::Sim; p <= FramePart::Dump; p = static_cast<FramePart>(static_cast<int>(p) + 1)) {
		add(" %s %.1f", FramePartName(p), part(p));
		if (p == FramePart::Resim) add(" (%d frames)", s.resimFrames);
	}
	add(" rest %.1f; between:", s.updateRestMs);
	for (FramePart p = FramePart::Overlay; p < FramePart::Count; p = static_cast<FramePart>(static_cast<int>(p) + 1))
		add(" %s %.1f", FramePartName(p), part(p));
	add(" rest %.1f", s.betweenRestMs);
	if (skipped > 0) add("; %d more slow frames not logged", skipped);
	return out;
}

} // namespace sfxt::net
