#pragma once

// The sound log's audit (log only, never part of the sound's behaviour): what each real sound did, one line when it starts
// to follow a stub (or another one, after a rollback) and one when its player stops playing it, so a run's log says which
// of the final frames' sounds were heard, how late, and which were heard without having happened; and, for an offline
// battle, how long the game's own sounds play, the baseline the netplay lines are read against.

#include <cstdint>
#include <unordered_map>
#include <vector>

#include "BattleSound.hxx"

namespace sfxt::game {

class SoundAudit {
public:
	SoundAudit(const SoundGame& game, const SoundLog& log) : game_(game), log_(log) {}

	void Reset();                                   // a new battle
	void AfterSync(const net::SoundStubs& stubs, int frame, bool fight);
	void NativePlayed(const net::SoundArgs& args, std::uint32_t handle);
	void NativeFrame();                             // an offline frame
	void ActorGone(void* actor);

private:
	struct Heard {
		std::uint32_t stub;
		int stubFrame, since, startFrame; // since: the Sync it started in (held frames count); startFrame: the netplay frame
		bool startFight, playing, seen;
	};
	struct NativeSound {
		net::SoundArgs args;
		std::uint32_t handle;
		int since;
	};

	const SoundGame& game_;
	const SoundLog& log_;
	std::unordered_map<std::uint32_t, Heard> heard_; // by the real sound's handle
	int syncs_ = 0;
	std::vector<NativeSound> native_;
	int nativeFrames_ = 0;
};

} // namespace sfxt::game
