// MIT License. Copyright (c) 2026 FRaccie (see LICENSE). Copied byte for byte from src/sfxt/net/SoundStubs.hxx (commit c93e35f7),
// the original since deleted with the old netcode. The lines below it are its own.
// Battle sounds in netplay, as Ember's "pure sounds". Inside a netplay simulated frame the sound Actor plays nothing:
// each Play becomes a stub (its arguments and frame), and the stubs are saved and restored with the GGPO frame, so a
// replay gets the same handles and IsPlaying answers as the first pass, on every peer. After each frame Sync makes the
// real sounds follow the stubs: one a rollback took back is stopped, one it added starts, one it kept plays on. In
// Ember a stub plays until stopped or pushed out of its category; here (BETA13) it also ends on the frame its cue's length
// says, below.
//
// BETA6 (voices that "sound strange" online): since stubs never end, a category is always full after a few sounds, so
// every new one pushed out the oldest stub, and Sync then cut that stub's real sound: a long voice line was cut by the
// next grunts and hits. The Actor's own Play (C 0x87C6A0, its picker C 0x49C020 / 0x49BCF0, Hex-Rays 2026-11-11) takes
// a free player first, steals a busy one only when its cue is <= the new one's (-2 never), else fails. So a stub
// pushed out only by the count lets its real sound play out (it is released, not stopped), and the Actor's real Play
// in Sync makes the offline choice. A rollback that brings the stub back takes its released sound back too.
//
// Outside those frames (menus, offline battles, the sidecar's own checks) every call is the Actor's own, except two
// cases: a resimulated frame plays nothing (a check that rolls back without GGPO), and a stub handle never reaches the
// Actor (it is no player of its; render-time code or a battle whose netplay ended can still hold one): it reads as a
// sound that has ended, and stopping it changes nothing.
//
// BETA13 ("evil", metallic voices online): the game sets up each sound right after its Play, through the handle: the
// Actor's SetCallback (vf +0x44, C 0x87B050) and SetPosition (vf +0x48, C 0x87AFE0). On a stub both were lost, so every
// voice played without its per-frame callback (C 0x8AA010: AISAC Pan and PDR_EFX) and every hit at the default position.
// Now a stub keeps its callback and position (saved and restored with the frame), and each Sync applies them to the real
// sound. The CRI player lookups of a stub (vf +0x3C / +0x40) still find nothing, as in beta 12: their answer would come
// from the real sounds, which no rollback restores, and their callers change their own components only when it is not
// null (C 0xB52EB0, 0x890FF0).
// DETERMINISM: the callback never runs inside a simulated frame. The real player keeps the Actor's default callback (its
// Play resets it, C 0xB0F540 -> 0x49C5D0), so its tick (the Actor's update task C 0x87D560 -> 0x87C9C0 -> 0xB0F490, in the
// battle's task list, so inside the sim) runs nothing of the game's for it, as in beta 12; Sync runs the stub's callback
// once per frame instead, after the frame, through the backend (Follow), only while the real player plays. And the one
// callback with an effect on the sim, the voice chain's (C 0x8AB680: when the real sound ends it fires the next voice
// event, C 0x8AAFE0, which plays, writes the voice component and draws the sim's random numbers), is never run: the
// sidecar swaps it for its own tail, the Pan/PDR_EFX part (C 0x8AA010), when it is set (SetCallback's swap). Real-audio
// timing differs per machine, so a voice chained on the end of the one before it cannot be part of the sim's audio
// timing; it is part of the sim's own frames instead (the end below).
// THE END (BETA13, "a character says nothing more after a chained line"): a stub that never ends kept answering its cue to
// the voice's priority check (C 0x8AB800: a new line plays only when Cue(the last one) <= its priority), so after one
// high priority line that character was silent for the rest of the round, on each machine after a different line. Now a
// stub ends on a sim frame: the backend gives the cue's length in frames at Play (the sidecar's: the cue's Length in its
// ACB's CueTable, the same file on every machine; 0 for an unknown or looping one, which never ends), the stub keeps
// end = its tick + the length, plus delay + 1 for a Play with a delay (the player starts on its tick after it), and each simulated frame (the tick, saved and restored with the stubs)
// first ends the stubs whose end it reached: they read as ended sounds, their real sounds play out (released, as a
// push-out), and a voice chain's stub runs the chain (the backend's ChainEnded, the part of C 0x8AB680 that fires the
// next voice event) inside that frame, so its plays are stubs and its random numbers the sim's. One exception to the
// playing out: the real sound runs a few frames past its cue's length, and when the Actor refuses the next real sound
// of its category in those frames, Sync stops that tail and plays it (PlayOverEnded).
// The take-back match (BETA13): a stop, a push-out or a take-back by a rollback names one instance, the stub's handle
// (category | 0xFF00 | serial << 16, saved with the frame), not its arguments and frame: before FIGHT the frame number
// did not advance, so two plays of one sound matched each other ("17 taken back by a rollback" with no rollback).
//
// ITEM 24 (loops that never stopped online, 2026-12-07): the Actor never takes the player of a sound with a priority below 0
// (Alisa's chainsaw stance and Pandora's loop play at -2): offline such a sound keeps its player until its own Stop. The
// push-out above ignored that, so a loop, which never ends, became the oldest stub of its category and was pushed out; its
// real sound was released, the game's later Stop of its handle reached nothing, and it played on. Now HoldsItsPlayer is the one
// rule: a full category pushes out the oldest stub the Actor could take, and when there is none the Play fails (handle 0), as
// the Actor's does; PlayOverEnded uses the same rule. That is the picker's "never a held player" half only: its other half
// (a busy player is taken only when its priority is not above the new one's) stays with the real Actor's Play in Sync, as
// before. A released sound whose stub had no length (a loop of priority 0 or more, or a cue the backend could not read)
// cannot end by itself, so it stays listed (at most kEndlessKept; past that the oldest is stopped, as the Actor would steal
// its player) and EndNetplay stops it. And a Stop reaches the real sound wherever it is: a
// stub already gone (pushed out, ended) records the stop by its handle, and Sync applies every stop to the real, parked and
// released sounds that follow that handle. This changes stub handles and Play answers, which both machines of a room keep in
// step: a build with it cannot play against one without it.
//
// Header-only and free of Windows and game includes: the sidecar (Sidecar.cxx, over the Actor's Play/Stop) and the unit
// tests share it.
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <limits>
#include <vector>

namespace sfxt::net {
struct SoundArgs {
	void* actor = nullptr;
	int category = 0, a = 0, b = 0, cue = 0, e = 0;
	bool operator==(const SoundArgs& o) const {
		return actor == o.actor && category == o.category && a == o.a && b == o.b && cue == o.cue && e == o.e;
	}
};

// What the game's SetCallback set: a member function and its object (the {fn, object} the binder C 0x489460 builds).
struct SoundCallback {
	uint32_t fn = 0, object = 0;
	bool operator==(const SoundCallback& o) const { return fn == o.fn && object == o.object; }
};

// SetPosition's vec4 (the Actor's player +0x50).
struct SoundPosition {
	float xyzw[4] = {};
	bool set = false;
};

struct Sound {
	SoundArgs args;
	int frame = 0;        // the frame that played it (for the log, and how late a sound first synced after it starts)
	uint32_t handle = 0;  // a stub's: what the sim got; a real one's: the Actor's
	uint32_t stub = 0;    // a real one's: the handle of the stub it follows (or followed, once released)
	SoundCallback callback;
	SoundPosition position;
	uint32_t end = 0;     // a stub's: the tick it ends on (0: never); a released real one's: its stub's, when it ended on it
	bool chain = false;   // a stub's: its callback was the voice chain (cut to its tail), whose chain part runs at the end
	uint32_t start = 0;   // a stub's: the tick of its Play
};

// What a rollback saves and restores with the frame. A stub's serial counts the stubs of its own category only: a
// fighter's voice handle (categories 9..12, which the voice component keeps, E8) must not depend on how many sounds
// another category played in the frame. One shared serial made it depend on every stub sound: the stage's (a replay ran
// its script once more, E8 at 1384, 2026-12-03) and, between two machines with different graphics settings, whatever
// sound-playing presentation the quality level adds (the determinism lane, 2026-12-04: E8 differed in Peers on 10,333 of
// 10,876 frames with every gameplay memento equal).
struct SoundStubState {
	std::vector<Sound> playing;
	std::array<uint16_t, 256> serials{}; // per category (the handle's low byte)
	uint32_t tick = 0; // simulated frames so far (each Frame scope is one)
};

// The Actor's own Play and Stop (the sidecar's are the game's, a test's records the calls).
struct SoundBackend {
	virtual uint32_t Play(const SoundArgs& args) = 0;
	virtual void Stop(void* actor, uint32_t handle) = 0;
	// Once per Sync (never inside a frame), for a real sound whose stub has a callback or a position: set the position
	// and run the callback once, as the Actor's tick would, while the real player still plays (the sidecar's checks the
	// player; a callback that returns 0 stops it, as in the tick). started: its first, right after its Play.
	virtual void Follow(const Sound& real, bool started) = 0;
	// At a stub's Play: its cue's length in frames (0: unknown or looping, the stub never ends). The same on every machine.
	virtual uint32_t LengthFrames(const SoundArgs& args) = 0;
	// Inside a frame, for a voice chain's stub that ended in it: run the chain (the stub's callback object is the voice).
	virtual void ChainEnded(const Sound& stub) = 0;
	// Right after Sync's Play of a stub that a rollback brought up `frames` simulated frames after its own (the sim had
	// not played it when its frame was first shown): the real sound starts that far into its cue, in time with the
	// picture, instead of from its beginning that late.
	// False: it starts from its beginning after all (no length known, or the build has no start time).
	virtual bool StartLate(const Sound& /*real*/, uint32_t /*frames*/) { return false; }

protected:
	~SoundBackend() = default;
};

// Player 0xFF: a stub handle, which no Actor call accepts as a real one (the Actor's handle is category | player << 8 |
// serial << 16, and a category has far fewer than 255 players).
constexpr bool IsStubHandle(uint32_t handle) { return (handle & 0xFF00) == 0xFF00; }

// The Actor never takes the player of a sound whose priority (SoundArgs::cue) is below 0: it keeps the player until its own
// Stop (the loops play at -2). The one rule for the push-out of a full category and for a sound in the way of a later Play.
constexpr bool HoldsItsPlayer(const SoundArgs& args) { return args.cue < 0; }

class SoundStubs {
public:
	enum class How { Real, Stub, Dropped };
	struct Played {
		uint32_t handle;
		How how;
	};

	explicit SoundStubs(SoundBackend& real) : real_(real) {}

	// SetCallback stores `to` for a callback of `from` (the sidecar: 0x8AB680, the voice chain, -> 0x8AA010, its own tail
	// without the chain; see the top). 0: none.
	void SwapCallback(uint32_t from, uint32_t to) { swap_ = Swap{from, to}; }
	uint32_t SwapFrom() const { return swap_.from; }

	// While one is open, the thread is inside a netplay simulated frame: Play makes stubs. An RAII scope around the
	// simulated update (the sidecar's NetSimUpdate, which only netplay and lab battles run, and the sync test's frame),
	// never decided from game state, so nothing else can leave the stubs on.
	class Frame {
	public:
		explicit Frame(SoundStubs& stubs) : stubs_(stubs), was_(stubs.stubbing_) { stubs_.stubbing_ = true; }
		~Frame() { stubs_.stubbing_ = was_; }
		Frame(const Frame&) = delete;
		Frame& operator=(const Frame&) = delete;

	private:
		SoundStubs& stubs_;
		bool was_;
	};

	bool Stubbing() const { return stubbing_; }

	// What happened to the real sounds, for the battle's sound line (the sidecar logs and resets it).
	struct Counts {
		unsigned stubs = 0, pushedOut = 0, started = 0, stopped = 0, retaken = 0, maxStartsPerSync = 0, callbacks = 0,
			 positions = 0, swapped = 0, categoryStops = 0, ended = 0, chained = 0, madeRoom = 0, startedLate = 0,
			 parked = 0, restarted = 0;
	};
	const Counts& Tally() const { return counts_; }
	// Syncs a real sound no stub claims plays on before it is stopped (a rollback can still bring its stub back: two
	// rollbacks in a row whose predictions of the other side differ take a sound away and give it back).
	static constexpr int kParkedSyncs = 3;
	void ClearTally() { counts_ = {}; }

	// A simulated frame begins, inside its Frame scope (NetSimUpdate, after its random number and FPU swap, live and
	// replayed alike; the sync test's outer scope does not tick): its tick, then the stubs whose end it reached end, their
	// real sounds play out, and a voice chain's runs its chain inside this frame (its plays are stubs, after the scan).
	void BeginFrame() {
		if (!stubbing_) return;
		++state_.tick;
		ended_.clear();
		for (auto stub = state_.playing.begin(); stub != state_.playing.end();)
			if (stub->end && stub->end <= state_.tick) {
				ended_.push_back(*stub);
				pushed_.push_back(*stub);
				stub = state_.playing.erase(stub);
				++counts_.ended;
			} else ++stub;
		for (const Sound& stub : ended_)
			if (stub.chain) {
				++counts_.chained;
				real_.ChainEnded(stub);
			}
		ended_.clear();
	}

	// The Play hook's answer. capacity: the category's player count (0: none, Play fails as the Actor's would).
	// resimulating: a frame run again outside a netplay frame (plays nothing).
	Played Play(const SoundArgs& args, size_t capacity, int frame, bool resimulating) {
		if (!stubbing_) {
			if (resimulating) return {0, How::Dropped};
			return {real_.Play(args), How::Real};
		}
		if (!capacity) return {0, How::Stub};
		// A category has a fixed number of players; when they are all taken the oldest stub makes room.
		// ponytail: the Actor picks its own player (0x49b880), which may cut a different sound; only matters when a
		// category is full.
		auto same = [&](const Sound& s) { return s.args.actor == args.actor && s.args.category == args.category; };
		if (static_cast<size_t>(std::count_if(state_.playing.begin(), state_.playing.end(), same)) >= capacity) {
			const auto takeable = std::find_if(state_.playing.begin(), state_.playing.end(),
			                                   [&](const Sound& s) { return same(s) && !HoldsItsPlayer(s.args); });
			if (takeable == state_.playing.end()) return {0, How::Stub}; // every player is held: the Actor's own Play fails
			pushed_.push_back(*takeable);
			state_.playing.erase(takeable);
			++counts_.pushedOut;
		}
		uint16_t& serial = state_.serials[static_cast<uint8_t>(args.category)];
		if (++serial == 0) serial = 1;
		++counts_.stubs;
		const uint32_t handle = static_cast<uint32_t>(args.category & 0xFF) | 0xFF00u | static_cast<uint32_t>(serial) << 16;
		// The Actor's player starts a delayed sound (e frames) on its tick after them (C 0xB0F490), then it plays its length.
		const uint32_t length = real_.LengthFrames(args);
		const uint32_t end = length ? state_.tick + (args.e > 0 ? static_cast<uint32_t>(args.e) + 1 : 0) + length : 0;
		state_.playing.push_back({args, frame, handle, 0, {}, {}, end, false, state_.tick});
		return {handle, How::Stub};
	}

	// The Actor's SetCallback and SetPosition on a stub handle (false: a real handle, the Actor's own runs). Inside a frame
	// they are kept with the stub (so a rollback restores them); outside it the stub reads as ended and nothing changes.
	bool SetCallback(void* actor, uint32_t handle, SoundCallback callback) {
		if (!IsStubHandle(handle)) return false;
		const bool chain = callback.fn && callback.fn == swap_.from;
		if (chain) {
			callback.fn = swap_.to;
			++counts_.swapped;
		}
		if (stubbing_)
			if (auto stub = FindStub(actor, handle); stub != state_.playing.end()) {
				stub->callback = callback;
				stub->chain = chain;
				++counts_.callbacks;
			}
		return true;
	}
	bool SetPosition(void* actor, uint32_t handle, const float (&xyzw)[4]) {
		if (!IsStubHandle(handle)) return false;
		if (stubbing_)
			if (auto stub = FindStub(actor, handle); stub != state_.playing.end()) {
				std::copy(xyzw, xyzw + 4, stub->position.xyzw);
				stub->position.set = true;
				++counts_.positions;
			}
		return true;
	}

	// RoundStart / MatchStart / MatchRestart (the Actor's message handler C 0x87D9D0) stop every player of categories
	// [first, last) at once (C 0x49BE30, without Stop). Inside a frame that is the sim's stop of their stubs: Sync stops
	// their real sounds and those pushed out and playing out (the Actor's own stop of the real players is not run inside a
	// frame, or a replay of the round start would cut the real sounds of the stubs it plays again). Returns true when
	// answered here; outside a frame the Actor's own runs.
	bool StopCategories(void* actor, int first, int last) {
		if (!stubbing_) return false;
		auto in = [&](const Sound& s) { return s.args.actor == actor && s.args.category >= first && s.args.category < last; };
		for (auto stub = state_.playing.begin(); stub != state_.playing.end();)
			if (in(*stub)) stub = StopStubAt(stub);
			else ++stub;
		cut_.push_back({actor, first, last});
		++counts_.categoryStops;
		return true;
	}

	// True when answered here; false when the Actor's own Stop should run (a real handle).
	bool Stop(void* actor, uint32_t handle) {
		if (!IsStubHandle(handle)) return false;
		// Outside a frame the stubs are the sim's state, which only the sim changes: a stub handle stops nothing there.
		// A stub already gone (pushed out of its category, ended) leaves its real sound playing out: the stop is kept by handle.
		if (stubbing_) {
			if (auto stub = FindStub(actor, handle); stub != state_.playing.end()) StopStubAt(stub);
			else gone_.push_back({actor, handle});
		}
		return true;
	}

	// IsPlaying and the cue for a stub handle (nullopt: a real handle, the Actor answers). Outside a frame a stub handle
	// reads as a sound that has ended (0, cue -1), what the Actor answered for a handle that is none of its players.
	std::optional<int> Playing(void* actor, uint32_t handle) const {
		if (!IsStubHandle(handle)) return std::nullopt;
		return stubbing_ && FindStub(actor, handle) != state_.playing.end() ? 1 : 0;
	}
	std::optional<int> Cue(void* actor, uint32_t handle) const {
		if (!IsStubHandle(handle)) return std::nullopt;
		auto stub = FindStub(actor, handle);
		return stubbing_ && stub != state_.playing.end() ? stub->args.cue : -1;
	}

	// After a netplay frame and any rollback before it: make the real sounds follow the stubs. A stub met for the first
	// time after later frames ran (its frame replayed) starts that far into its cue (SF4 Ember's rule: every live stub is
	// heard at once).
	void Sync() {
		if (restarting_) {
			StopFollower([](const Sound& s) { return s.args.category != 0; });
			restarting_ = false;
		}
		// A stop the sim made is for one instance: the real sound started for that stub (its handle). One already
		// stopped (before a rollback replayed the same stop) matches nothing, rather than cutting a newer copy.
		for (const Sound& stopped : stopped_) StopFollower([&](const Sound& r) { return Follows(r, stopped); });
		stopped_.clear();
		// A stop of a stub that was already gone knows only its handle (the instance, as serials are never reused in a timeline).
		for (const GoneStop& gone : gone_) StopFollower([&](const Sound& r) { return r.args.actor == gone.actor && r.stub == gone.handle; });
		gone_.clear();
		// A stub pushed out of a full category: its real sound plays out (the Actor reuses or steals its player itself),
		// without its callback: the callback's object (a SoundControlComponent, a voice component) belongs to the sim,
		// which may free it once no stub of it is left (its destructor, C 0x47E100, stops no sound). Only a real sound
		// whose stub is alive this Sync runs its callback; a take-back by a rollback gets it again from the stub.
		for (const Sound& pushed : pushed_) {
			auto real = std::find_if(real_sounds_.begin(), real_sounds_.end(), [&](const Sound& r) { return Follows(r, pushed); });
			if (real == real_sounds_.end()) continue;
			Sound released = *real;
			released.callback = {};
			released.end = pushed.end && pushed.end <= state_.tick ? pushed.end : 0;
			playingOut_.push_back({released, PlayingOut::Why::Released, 0, pushed.end ? PlayingOut::Ends::Itself : PlayingOut::Ends::Never});
			real_sounds_.erase(real);
		}
		pushed_.clear();
		// A round start cut its categories: the sounds playing out in them stop too.
		for (const Cut& cut : cut_) {
			const auto inCut = [&](const Sound& r) { return r.args.actor == cut.actor && r.args.category >= cut.first && r.args.category < cut.last; };
			for (auto p = playingOut_.begin(); p != playingOut_.end();)
				if (inCut(p->sound)) {
					real_.Stop(p->sound.args.actor, p->sound.handle);
					++counts_.stopped;
					p = playingOut_.erase(p);
				} else ++p;
		}
		cut_.clear();
		KeepNewestReleased();
		// Each stub keeps its own real sound: first the one started for its handle, then (a replay that played other
		// sounds before it moved its serial) any left over of the same arguments. Real sounds left over are stopped, then
		// stubs left over start.
		// kept_, matched_ and start_ are members only to reuse their storage; start_ points into state_.playing, valid
		// within this call (Sync does not re-enter: the backend's Play is the Actor's own, not the hook).
		kept_.assign(real_sounds_.size(), false);
		matched_.assign(state_.playing.size(), false);
		start_.clear();
		auto keep = [&](size_t i, const Sound& stub) {
			kept_[i] = true;
			Sound& real = real_sounds_[i];
			real.frame = stub.frame;
			real.stub = stub.handle;
			real.callback = stub.callback;
			real.position = stub.position;
		};
		for (size_t s = 0; s < state_.playing.size(); ++s)
			for (size_t i = 0; i < real_sounds_.size(); ++i)
				if (!kept_[i] && Follows(real_sounds_[i], state_.playing[s])) {
					keep(i, state_.playing[s]);
					matched_[s] = true;
					break;
				}
		for (size_t s = 0; s < state_.playing.size(); ++s) {
			if (matched_[s]) continue;
			const Sound& stub = state_.playing[s];
			size_t i = 0;
			while (i < real_sounds_.size() && (kept_[i] || !(real_sounds_[i].args == stub.args))) ++i;
			if (i < real_sounds_.size()) {
				keep(i, stub);
				continue;
			}
			// A rollback can bring back a pushed-out stub, or two corrections can erase a play then move it a
			// frame later. The same serial and arguments identify the sound while it is still playing out; the
			// corrected frame is not part of its identity. A stopped or expired sound is no longer in this list.
			auto back = std::find_if(playingOut_.begin(), playingOut_.end(),
			                         [&](const PlayingOut& p) { return Follows(p.sound, stub); });
			if (back != playingOut_.end()) {
				real_sounds_.push_back(back->sound);
				playingOut_.erase(back);
				kept_.push_back(true);
				keep(real_sounds_.size() - 1, stub);
				++counts_.retaken;
				continue;
			}
			start_.push_back(&stub);
		}
		// A real sound no stub claims any more is parked: it plays on, unfollowed, for kParkedSyncs more Syncs, and is
		// stopped then unless a rollback brings its stub back first (above). A sound the sim stops is stopped at once.
		for (auto p = playingOut_.begin(); p != playingOut_.end();)
			if (p->why == PlayingOut::Why::Parked && --p->syncsLeft == 0) {
				real_.Stop(p->sound.args.actor, p->sound.handle);
				++counts_.stopped;
				p = playingOut_.erase(p);
			} else ++p;
		size_t n = 0;
		for (size_t i = 0; i < real_sounds_.size(); ++i) {
			if (kept_[i]) real_sounds_[n++] = real_sounds_[i];
			else playingOut_.push_back({real_sounds_[i], PlayingOut::Why::Parked, kParkedSyncs}), ++counts_.parked;
		}
		real_sounds_.resize(n);
		// The kept go on with their callbacks, once per frame (the new ones below, right at their start); each follows a
		// stub alive now. The released are not followed (see the push-out above).
		for (const Sound& real : real_sounds_)
			if (Followed(real)) real_.Follow(real, false);
		// Kept even when Play fails (handle 0, which Stop ignores), so it is not retried late.
		for (const Sound* stub : start_) {
			// One stub, one real start: a second start for the same stub (its handle, frame and arguments) within the
			// last kRecentStarts is a restart the player hears twice (the audit's DEFECT; Tally().restarted).
			const auto again = std::find_if(recentStarts_.begin(), recentStarts_.end(), [&](const Sound& r) {
				return r.handle == stub->handle && r.frame == stub->frame && r.args == stub->args;
			});
			if (again != recentStarts_.end()) ++counts_.restarted;
			recentStarts_[nextRecent_++ % recentStarts_.size()] = *stub;
			uint32_t handle = real_.Play(stub->args);
			if (!handle) handle = PlayOverEnded(stub->args);
			real_sounds_.push_back({stub->args, stub->frame, handle, stub->handle, stub->callback, stub->position});
			// A delayed Play is late by the same frames: the Actor counts its whole delay again from this Play, where the
			// stub's began at its own tick.
			if (handle && state_.tick > stub->start && real_.StartLate(real_sounds_.back(), state_.tick - stub->start))
				++counts_.startedLate;
			if (Followed(real_sounds_.back())) real_.Follow(real_sounds_.back(), true);
		}
		counts_.started += static_cast<unsigned>(start_.size());
		counts_.maxStartsPerSync = (std::max)(counts_.maxStartsPerSync, static_cast<unsigned>(start_.size()));
		start_.clear();
	}

	// The WIN has committed an in-place restart. Keep the music, clock and
	// handle serials. Retire old effects and voices before matching the next
	// game's sounds, even if its first frame asks for the same cue.
	void RestartGame() {
		std::erase_if(state_.playing, [](const Sound& s) { return s.args.category != 0; });
		restarting_ = true;
	}

	// The battle's netplay ended and the rest of it is local (a session dropped, closed or never opened): no Sync comes
	// any more, so every real sound a stub started is stopped here and the stubs are forgotten. The sim's stub handles
	// then read as ended sounds, and the local sim starts again what it polls. Not for inside a frame.
	void EndNetplay() {
		for (const Sound& real : real_sounds_) real_.Stop(real.args.actor, real.handle);
		for (const PlayingOut& p : playingOut_)
			if (p.why == PlayingOut::Why::Parked || p.ends == PlayingOut::Ends::Never) // the other released play out to their end
				real_.Stop(p.sound.args.actor, p.sound.handle);
		playingOut_.clear();
		state_ = {};
		restarting_ = false;
		real_sounds_.clear();
		stopped_.clear();
		gone_.clear();
		pushed_.clear();
		cut_.clear();
	}

	// The saved and restored part (GGPO save/load).
	const SoundStubState& State() const { return state_; }
	void Restore(const SoundStubState& state) { state_ = state; }

	// A new battle: nothing carries over.
	// A new battle: every list is forgotten without a stop. A battle's sounds are stopped by its EndNetplay; a Stop here
	// could reach an Actor that went with the battle before (freed).
	void Reset() {
		state_ = {};
		restarting_ = false;
		real_sounds_.clear();
		stopped_.clear();
		gone_.clear();
		pushed_.clear();
		cut_.clear();
		playingOut_.clear();
		recentStarts_ = {};
	}

	// The Actor is destroyed: forget its sounds (its players went with it).
	void ActorGone(void* actor) {
		Forget(state_.playing, actor);
		Forget(real_sounds_, actor);
		std::erase_if(playingOut_, [actor](const PlayingOut& p) { return p.sound.args.actor == actor; });
		Forget(stopped_, actor);
		std::erase_if(gone_, [actor](const GoneStop& g) { return g.actor == actor; });
		Forget(pushed_, actor);
		cut_.erase(std::remove_if(cut_.begin(), cut_.end(), [actor](const Cut& c) { return c.actor == actor; }), cut_.end());
	}
	static void Forget(std::vector<Sound>& sounds, void* actor) {
		sounds.erase(std::remove_if(sounds.begin(), sounds.end(), [actor](const Sound& s) { return s.args.actor == actor; }), sounds.end());
	}

	const std::vector<Sound>& RealSounds() const { return real_sounds_; }

	// A real sound no stub follows any more that still plays: one whose stub was pushed out of its full category plays
	// out to its end (the newest kReleasedKept are kept; a rollback that brings the stub back takes it back), one no stub
	// claimed at a Sync is parked for kParkedSyncs more Syncs (a later rollback may bring its stub back) and then stopped.
	// A released sound whose stub had no length (a loop, or a cue the backend could not read) never ends: it is never let go
	// of (Ends::Never), only a stop of its handle, a round start's category cut or EndNetplay ends it.
	struct PlayingOut {
		enum class Why : std::uint8_t { Released, Parked };
		enum class Ends : std::uint8_t { Itself, Never };
		Sound sound;
		Why why;
		int syncsLeft; // Parked only
		Ends ends = Ends::Itself; // Released only
	};
	const std::vector<PlayingOut>& PlayingOutSounds() const { return playingOut_; }

private:
	// Stops every real sound that matches, wherever it is: started, parked or released. Every one: a rollback can leave a
	// sound of a timeline it took back under the same stub handle as the live one.
	template <class Match> void StopFollower(Match match) {
		for (auto real = real_sounds_.begin(); real != real_sounds_.end();)
			if (match(*real)) {
				real_.Stop(real->args.actor, real->handle);
				real = real_sounds_.erase(real);
				++counts_.stopped;
			} else ++real;
		for (auto held = playingOut_.begin(); held != playingOut_.end();)
			if (match(held->sound)) {
				real_.Stop(held->sound.args.actor, held->sound.handle);
				held = playingOut_.erase(held);
				++counts_.stopped;
			} else ++held;
	}
	// The released that end by themselves beyond the newest kReleasedKept are let go (they play out, unlisted); those that
	// never end beyond the newest kEndlessKept are stopped, the oldest first (the Actor would have stolen their players).
	void KeepNewestReleased() {
		const auto released = [](PlayingOut::Ends ends) {
			return [ends](const PlayingOut& p) { return p.why == PlayingOut::Why::Released && p.ends == ends; };
		};
		LetGoOldest(released(PlayingOut::Ends::Itself), kReleasedKept, false);
		LetGoOldest(released(PlayingOut::Ends::Never), kEndlessKept, true);
	}
	template <class Which> void LetGoOldest(Which which, size_t kept, bool stop) {
		size_t listed = static_cast<size_t>(std::count_if(playingOut_.begin(), playingOut_.end(), which));
		for (auto p = playingOut_.begin(); listed > kept && p != playingOut_.end();)
			if (which(*p)) {
				if (stop) {
					real_.Stop(p->sound.args.actor, p->sound.handle);
					++counts_.stopped;
				}
				p = playingOut_.erase(p);
				--listed;
			} else ++p;
	}
	std::vector<Sound>::const_iterator FindStub(void* actor, uint32_t handle) const {
		return std::find_if(state_.playing.begin(), state_.playing.end(), [&](const Sound& s) { return s.args.actor == actor && s.handle == handle; });
	}
	std::vector<Sound>::iterator FindStub(void* actor, uint32_t handle) {
		return std::find_if(state_.playing.begin(), state_.playing.end(), [&](const Sound& s) { return s.args.actor == actor && s.handle == handle; });
	}
	std::vector<Sound>::iterator StopStubAt(std::vector<Sound>::iterator stub) {
		stopped_.push_back(*stub);
		return state_.playing.erase(stub);
	}
	// The Actor refused a stub's real sound: every player of its category is busy with a cue (priority) above its own. A
	// sound playing out past its end is over for the sim (its stub ended on its length, and the voice's priority check
	// then let this one play), but the real one runs a few frames longer than its cue's length, and in those frames the
	// Actor still counts it: a priority 1 line's tail left the next priority 0 line unheard. Such a sound makes room, the
	// oldest first, until the Play succeeds: one that ended within kTailTicks (measured tails: up to 10 frames; an older
	// one has long stopped by itself) and that the Actor would not have stolen itself (a cue of 0 or more that is not
	// above the new one's is no blocker; a negative one is taken for one). One pushed out by the count (no end reached)
	// is left to the Actor's choice.
	uint32_t PlayOverEnded(const SoundArgs& args) {
		for (auto p = playingOut_.begin(); p != playingOut_.end();) {
			const Sound* r = &p->sound;
			const bool inTheWay = HoldsItsPlayer(r->args) || r->args.cue > args.cue;
			if (p->why == PlayingOut::Why::Released && inTheWay && r->end && r->end + kTailTicks > state_.tick && r->args.actor == args.actor &&
			    r->args.category == args.category) {
				real_.Stop(r->args.actor, r->handle);
				p = playingOut_.erase(p);
				if (const uint32_t handle = real_.Play(args)) {
					++counts_.madeRoom;
					return handle;
				}
			} else ++p;
		}
		return 0;
	}
	// The real sound started for this stub (its handle; the arguments too, as a replay can give one handle to another
	// sound).
	static bool Follows(const Sound& real, const Sound& stub) { return real.stub == stub.handle && real.args == stub.args; }
	static bool Followed(const Sound& real) { return real.handle && (real.callback.fn || real.position.set); }

	struct Cut {
		void* actor;
		int first, last;
	};
	struct GoneStop {
		void* actor;
		uint32_t handle;
	};

	SoundBackend& real_;
	bool stubbing_ = false;
	bool restarting_ = false;
	SoundStubState state_;
	std::vector<Sound> real_sounds_;  // started by Sync
	std::vector<Sound> stopped_;      // stopped by the sim since the last Sync
	std::vector<GoneStop> gone_;      // stops of stubs that were already gone, since the last Sync
	std::vector<Sound> pushed_;       // pushed out of a full category, or ended, since the last Sync
	std::vector<Sound> ended_;        // BeginFrame's scratch
	std::vector<Cut> cut_;            // categories a round start cut since the last Sync
	std::vector<PlayingOut> playingOut_; // released and parked real sounds, oldest first (PlayingOut)
	std::array<Sound, 64> recentStarts_{}; // the stubs of the last real starts (restart check)
	size_t nextRecent_ = 0;
	struct Swap {
		uint32_t from = 0, to = 0;
	} swap_;
	static constexpr size_t kReleasedKept = 32;
	static constexpr size_t kEndlessKept = 16;
	static constexpr uint32_t kTailTicks = 30; // PlayOverEnded: how long after its stub's end a real sound may still play
	Counts counts_;
	std::vector<bool> kept_, matched_; // Sync's scratch
	std::vector<const Sound*> start_; // Sync's scratch
};

} // namespace sfxt::net
