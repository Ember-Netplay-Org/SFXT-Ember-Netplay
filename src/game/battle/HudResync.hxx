#pragma once

// The HUD's two simulation-driven Flash movies across a rollback: the cockpit's life bars and the announcer's banner
// (docs/design/EMBER_ROLLBACK_CORE.md sections 3.4 R51-R53, 4.8 and 5.2; EMBER_ROLLBACK_INGAME.md, the K.O. banner).
// The simulation only sends both movies requests; what a request starts plays on in the movie, which no memento holds.
// So each keeps a cache of what the simulation has asked for (battle state: saved with every frame and restored with
// it), a request in a replayed frame moves the cache only, and after each outer frame the movie is brought to the cache
// wherever a rollback made the two differ. Without a rollback the game's own requests keep movie and cache together and
// nothing here reaches the engine.
//
// The cockpit swaps a team's life bars when the simulation tags a fighter in, but only while its cached point index still
// names the fighter tagging out, and that cache is in no memento: a tag a rollback took back left the bars on the wrong
// fighter for the rest of the battle. So the cockpit's own cache (4 words: current and previous point index of side 0,
// then side 1) is the cache.
//
// The announcer (Battle::HUD::Announce::Detail::Actor) plays "Round 1", "Fight", "K.O.", "Time Over" ... when the round's
// flow asks it to (S 0xB4EB40 -> the actor's slot 11, RequestToPlay, a Flash call on its movie). The K.O. request comes on
// the Finish scene's first update, a frame a rollback can go back behind: every replay across it asked again and the
// banner started over on the copy that rolled back, so two copies showed it at different points (the integrator's t1
// grab pair, frame 3005). Its cache is the number of requests since the battle began and the newest one's id. After a
// rollback: the same count and id is the banner already showing (nothing to do); a higher count or another id is a
// request the shown frames did not have (played now, up to the rollback's depth late); a lower count means the
// simulation took the shown request back (a K.O. that did not happen: the movie is cleared as at a round's start).
//
// The cockpit and the announcer followed are the first ones seen inside a netplay battle (BeginBattle to EndBattle);
// any other, and everything outside a netplay battle, is the game's alone, so a HUD actor that outlived its battle is
// never touched (SFXT-15). Inside one, the cockpit's own rewinding of its newest n events is turned off (n = 0): rollback
// restores the bars itself, and the rewinding undid each swap a frame later (R52). Everything runs on the game thread.
// Includes: BattleAddresses and HookSet (Windows and Detours), nothing of the library or netplay.

#include <array>
#include <cstdint>
#include <optional>

#include "game/BattleAddresses.hxx"
#include "game/HookSet.hxx"
#include "game/battle/RollbackWindow.hxx"

namespace sfxt::game {

// What a resync asks of the game, apart from the hooks.
class HudEngine {
public:
	virtual ~HudEngine() = default;
	// Swaps `side`'s life bars of `cockpit` from point index `from` to `to`, as the game does on a tag.
	virtual void Show(std::uint8_t* cockpit, int side, std::uint32_t from, std::uint32_t to) = 0;
	// Plays announcement `id` on `announcer`, as the round's flow asks it to.
	virtual void Announce(void* announcer, int id) = 0;
	// Clears `announcer`'s movie, as a round's start does (its slot 13).
	virtual void ClearAnnouncer(void* announcer) = 0;
};

enum class HudChange {
	RunGame, // the game's swap runs now
	Absorb   // a replayed frame's swap: only the cache changed
};

class HudResync {
public:
	static constexpr int kSlots = static_cast<int>(kRollbackWindowFrames); // the save slots (the core uses 10)

	HudResync(); // over the game's own cockpit
	explicit HudResync(HudEngine& engine);
	HudResync(const HudResync&) = delete;
	HudResync& operator=(const HudResync&) = delete;
	~HudResync();

	// The change hook and the two cancel hooks, for the exe image at `image`. One owner per process: the hooks reach it
	// through a static set here.
	void InstallInto(HookSet& hooks, const BattleAddresses& addresses, const void* image = MainImage());

	void BeginBattle(); // a netplay battle starts: no cockpit followed, every slot empty
	void EndBattle();   // the cockpit is dropped

	void Save(int slot);    // the cache into the slot (nothing is followed yet: the slot stays empty)
	void Restore(int slot); // the slot's cache back (an empty slot: the cache before the first tag); the bars lag until AfterFrame
	void AfterFrame();      // after each outer frame: the bars follow the cache
	// The frame being simulated replays (SimFrame sets it around every frame): its swaps update the cache only.
	void SetReplaying(bool replaying) { replaying_ = replaying; }

	// The change hook's decision for a swap of `side` to point index `index` on `cockpit`.
	HudChange OnChange(std::uint8_t* cockpit, int side, std::uint32_t index);
	// The request hook's decision for announcement `id` on `announcer`.
	HudChange OnAnnounce(void* announcer, int id);
	bool Active() const { return active_; }

	// What the announcer's follower did in this battle, for the lab's battle line: requests the game played as they came,
	// requests of replayed frames absorbed, and after rollbacks announcements played late and banners cleared.
	struct AnnouncerTally {
		std::uint32_t played = 0, absorbed = 0, late = 0, cleared = 0;
	};
	const AnnouncerTally& Announcer() const { return tally_; }

	// Each side's point index as the cockpit's cache holds it (battle state: saved and restored with the frames), and as it
	// was before the battle's first tag; nullopt until a tag made the cockpit known. For the lab's coverage line.
	struct Points {
		std::array<std::uint32_t, 2> start{}, now{};
	};
	std::optional<Points> PointIndices() const {
		if (!cockpit_) return std::nullopt;
		return Points{{base_[0], base_[2]}, {CacheWords()[0], CacheWords()[2]}};
	}

private:
	using Cache = std::array<std::uint32_t, 4>;
	// The announcer's cache: requests since the battle began, and the newest one's id.
	struct Announced {
		std::uint32_t count = 0;
		int id = -1;
		bool operator==(const Announced& o) const { return count == o.count && id == o.id; }
		bool operator!=(const Announced& o) const { return !(*this == o); }
	};
	struct Slot {
		Cache words{};
		bool saved = false; // the cockpit's words (the announcer's cache is saved always)
		Announced announced;
	};

	std::uint32_t* CacheWords() const { return reinterpret_cast<std::uint32_t*>(cockpit_ + 8); }
	void FollowCockpit();
	void FollowAnnouncer();

	bool replaying_ = false;
	HudEngine* engine_;
	bool active_ = false;
	std::uint8_t* cockpit_ = nullptr; // cockpit data +0x44, adopted at the battle's first tag
	Cache base_{};                    // the cache before that tag
	std::array<std::uint32_t, 2> shown_{}; // the point index the bars show, per side
	void* announcer_ = nullptr;       // adopted at the battle's first announcement
	Announced announced_;             // what the simulation asked for
	Announced played_;                // what the movie was asked to play
	AnnouncerTally tally_;
	bool dirty_ = false;              // a rollback touched a cache since the last AfterFrame
	std::array<Slot, kSlots> slots_;
};

} // namespace sfxt::game
