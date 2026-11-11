// Battle sounds in netplay, as Ember's "pure sounds". Inside a netplay simulated frame the sound Actor plays nothing:
// each Play becomes a stub (its arguments and frame), and the stubs are saved and restored with the GGPO frame, so a
// replay gets the same handles and IsPlaying answers as the first pass, on every peer. After each frame Sync makes the
// real sounds follow the stubs: one a rollback took back is stopped, one it added starts, one it kept plays on. As in
// Ember, a stub plays until stopped or pushed out of its category, never ends by itself.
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
// Header-only and free of Windows and game includes: the sidecar (Sidecar.cxx, over the Actor's Play/Stop) and the unit
// tests share it.
// ponytail: volume/fade calls on a stub handle are dropped (Ember copies them over); add if a sound the sim fades keeps
// playing at full volume.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace sfxt::net {

struct SoundArgs {
	void* actor = nullptr;
	int category = 0, a = 0, b = 0, cue = 0, e = 0;
	bool operator==(const SoundArgs& o) const {
		return actor == o.actor && category == o.category && a == o.a && b == o.b && cue == o.cue && e == o.e;
	}
};

struct Sound {
	SoundArgs args;
	int frame = 0;        // the frame that played it
	uint32_t handle = 0;  // a stub's: what the sim got; a real one's: the Actor's
};

// What a rollback saves and restores with the frame.
struct SoundStubState {
	std::vector<Sound> playing;
	uint16_t serial = 0;
};

// The Actor's own Play and Stop (the sidecar's are the game's, a test's records the calls).
struct SoundBackend {
	virtual uint32_t Play(const SoundArgs& args) = 0;
	virtual void Stop(void* actor, uint32_t handle) = 0;

protected:
	~SoundBackend() = default;
};

// Player 0xFF: a stub handle, which no Actor call accepts as a real one (the Actor's handle is category | player << 8 |
// serial << 16, and a category has far fewer than 255 players).
constexpr bool IsStubHandle(uint32_t handle) { return (handle & 0xFF00) == 0xFF00; }

class SoundStubs {
public:
	enum class How { Real, Stub, Dropped };
	struct Played {
		uint32_t handle;
		How how;
	};

	explicit SoundStubs(SoundBackend& real) : real_(real) {}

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
		unsigned stubs = 0, pushedOut = 0, started = 0, stopped = 0, retaken = 0, maxStartsPerSync = 0;
	};
	const Counts& Tally() const { return counts_; }
	void ClearTally() { counts_ = {}; }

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
			pushed_.push_back(*std::find_if(state_.playing.begin(), state_.playing.end(), same));
			state_.playing.erase(std::find_if(state_.playing.begin(), state_.playing.end(), same));
			++counts_.pushedOut;
		}
		if (++state_.serial == 0) state_.serial = 1;
		++counts_.stubs;
		const uint32_t handle = static_cast<uint32_t>(args.category & 0xFF) | 0xFF00u | static_cast<uint32_t>(state_.serial) << 16;
		state_.playing.push_back({args, frame, handle});
		return {handle, How::Stub};
	}

	// True when answered here; false when the Actor's own Stop should run (a real handle).
	bool Stop(void* actor, uint32_t handle) {
		if (!IsStubHandle(handle)) return false;
		// Outside a frame the stubs are the sim's state, which only the sim changes: a stub handle stops nothing there.
		if (stubbing_)
			if (auto stub = FindStub(actor, handle); stub != state_.playing.end()) StopStub(stub);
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

	// After a netplay frame and any rollback before it: make the real sounds follow the stubs.
	void Sync() {
		// A stop the sim made is for one instance: the real sound started for that stub (same arguments and frame). One
		// already stopped (before a rollback replayed the same stop) matches nothing, rather than cutting a newer copy
		// of the same sound.
		for (const Sound& stopped : stopped_) {
			auto real = std::find_if(real_sounds_.begin(), real_sounds_.end(),
				[&](const Sound& r) { return r.args == stopped.args && r.frame == stopped.frame; });
			if (real == real_sounds_.end()) continue;
			real_.Stop(real->args.actor, real->handle);
			real_sounds_.erase(real);
			++counts_.stopped;
		}
		stopped_.clear();
		// A stub pushed out of a full category: its real sound plays out (the Actor reuses or steals its player itself).
		for (const Sound& pushed : pushed_) {
			auto real = std::find_if(real_sounds_.begin(), real_sounds_.end(),
				[&](const Sound& r) { return r.args == pushed.args && r.frame == pushed.frame; });
			if (real == real_sounds_.end()) continue;
			released_.push_back(*real);
			real_sounds_.erase(real);
		}
		pushed_.clear();
		if (released_.size() > kReleasedKept) released_.erase(released_.begin(), released_.end() - kReleasedKept);
		// Each stub keeps its own real sound of the same arguments (a replay may have moved its frame). Real sounds left
		// over are stopped, then stubs left over start.
		// kept_ and start_ are members only to reuse their storage; start_ points into state_.playing, valid within this
		// call (Sync does not re-enter: the backend's Play is the Actor's own, not the hook).
		kept_.assign(real_sounds_.size(), false);
		start_.clear();
		for (const Sound& stub : state_.playing) {
			size_t i = 0;
			while (i < real_sounds_.size() && (kept_[i] || !(real_sounds_[i].args == stub.args))) ++i;
			if (i == real_sounds_.size()) {
				// A rollback brought back a stub that had been pushed out: its released sound is still that sound.
				auto back = std::find_if(released_.begin(), released_.end(), [&](const Sound& r) { return r.args == stub.args && r.frame == stub.frame; });
				if (back != released_.end()) {
					real_sounds_.push_back(*back);
					released_.erase(back);
					kept_.push_back(true);
					++counts_.retaken;
					continue;
				}
				start_.push_back(&stub);
				continue;
			}
			kept_[i] = true;
			real_sounds_[i].frame = stub.frame;
		}
		size_t n = 0;
		for (size_t i = 0; i < real_sounds_.size(); ++i) {
			if (kept_[i]) real_sounds_[n++] = real_sounds_[i];
			else real_.Stop(real_sounds_[i].args.actor, real_sounds_[i].handle), ++counts_.stopped;
		}
		real_sounds_.resize(n);
		// Kept even when Play fails (handle 0, which Stop ignores), so it is not retried late.
		for (const Sound* stub : start_) real_sounds_.push_back({stub->args, stub->frame, real_.Play(stub->args)});
		counts_.started += static_cast<unsigned>(start_.size());
		counts_.maxStartsPerSync = (std::max)(counts_.maxStartsPerSync, static_cast<unsigned>(start_.size()));
		start_.clear();
	}

	// The battle's netplay ended and the rest of it is local (a session dropped, closed or never opened): no Sync comes
	// any more, so every real sound a stub started is stopped here and the stubs are forgotten. The sim's stub handles
	// then read as ended sounds, and the local sim starts again what it polls. Not for inside a frame.
	void EndNetplay() {
		for (const Sound& real : real_sounds_) real_.Stop(real.args.actor, real.handle);
		state_ = {};
		real_sounds_.clear();
		stopped_.clear();
		pushed_.clear();
		released_.clear(); // they play out
	}

	// The saved and restored part (GGPO save/load).
	const SoundStubState& State() const { return state_; }
	void Restore(const SoundStubState& state) { state_ = state; }

	// A new battle: nothing carries over.
	void Reset() {
		state_ = {};
		real_sounds_.clear();
		stopped_.clear();
		pushed_.clear();
		released_.clear();
	}

	// The Actor is destroyed: forget its sounds (its players went with it).
	void ActorGone(void* actor) {
		Forget(state_.playing, actor);
		Forget(real_sounds_, actor);
		Forget(stopped_, actor);
		Forget(pushed_, actor);
		Forget(released_, actor);
	}
	static void Forget(std::vector<Sound>& sounds, void* actor) {
		sounds.erase(std::remove_if(sounds.begin(), sounds.end(), [actor](const Sound& s) { return s.args.actor == actor; }), sounds.end());
	}

	const std::vector<Sound>& RealSounds() const { return real_sounds_; }

private:
	std::vector<Sound>::const_iterator FindStub(void* actor, uint32_t handle) const {
		return std::find_if(state_.playing.begin(), state_.playing.end(), [&](const Sound& s) { return s.args.actor == actor && s.handle == handle; });
	}
	std::vector<Sound>::iterator FindStub(void* actor, uint32_t handle) {
		return std::find_if(state_.playing.begin(), state_.playing.end(), [&](const Sound& s) { return s.args.actor == actor && s.handle == handle; });
	}
	void StopStub(std::vector<Sound>::iterator stub) {
		stopped_.push_back(*stub);
		state_.playing.erase(stub);
	}

	SoundBackend& real_;
	bool stubbing_ = false;
	SoundStubState state_;
	std::vector<Sound> real_sounds_;  // started by Sync
	std::vector<Sound> stopped_;      // stopped by the sim since the last Sync
	std::vector<Sound> pushed_;       // pushed out of a full category since the last Sync
	std::vector<Sound> released_;     // real sounds of pushed-out stubs, playing out (the newest kReleasedKept)
	static constexpr size_t kReleasedKept = 32;
	Counts counts_;
	std::vector<bool> kept_;          // Sync's scratch
	std::vector<const Sound*> start_; // Sync's scratch
};

} // namespace sfxt::net
