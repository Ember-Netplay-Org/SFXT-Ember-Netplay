#pragma once

// The announcer's banner across a rollback (HudResync.hxx says why): the requests the simulation made, kept per save
// slot, against the requests the movie was given. Policy only: the game is reached through AnnouncerEngine, the hook is
// HudResync's. Game thread only. Includes: the standard library only.

#include <array>
#include <cstdint>

#include "game/battle/RollbackWindow.hxx"

namespace sfxt::game {

// A hooked call's fate: the game's own call runs now, or only the cache moved (a replayed frame's).
enum class HudChange {
	RunGame,
	Absorb
};

// What the follower asks of the game.
class AnnouncerEngine {
public:
	virtual ~AnnouncerEngine() = default;
	// Plays announcement `id` on `announcer`, as the round's flow asks it to.
	virtual void Announce(void* announcer, int id) = 0;
	// Clears `announcer`'s movie, as a round's start does (its slot 13).
	virtual void ClearAnnouncer(void* announcer) = 0;
};

class AnnouncerFollower {
public:
	static constexpr int kSlots = static_cast<int>(kRollbackWindowFrames);

	// What the follower did in a battle, for the lab's battle line: requests the game played as they came, requests of
	// replayed frames absorbed, and after rollbacks announcements played late and banners cleared.
	struct Tally {
		std::uint32_t played = 0, absorbed = 0, late = 0, cleared = 0;
	};

	explicit AnnouncerFollower(AnnouncerEngine& engine) : engine_(&engine) {}

	void BeginBattle(); // nothing asked, every slot empty
	void EndBattle();   // the announcer is dropped
	void Save(int slot);
	void Restore(int slot); // the movie lags until AfterFrame
	// The request of announcement `id` on `announcer` in a frame that `replaying` or not.
	HudChange OnRequest(void* announcer, int id, bool replaying);
	// After each outer frame: the movie to the simulation's newest request.
	void AfterFrame();
	const Tally& Counts() const { return tally_; }

private:
	// The cache: requests since the battle began, and the newest one's id.
	struct Asked {
		std::uint32_t count = 0;
		int id = -1;
		bool operator==(const Asked& o) const { return count == o.count && id == o.id; }
		bool operator!=(const Asked& o) const { return !(*this == o); }
	};

	AnnouncerEngine* engine_;
	void* announcer_ = nullptr; // adopted at the battle's first request
	Asked asked_;               // what the simulation asked for
	Asked played_;              // what the movie was asked to play
	std::array<Asked, kSlots> slots_{};
	bool dirty_ = false;        // a restore since the last AfterFrame
	Tally tally_;
};

} // namespace sfxt::game
