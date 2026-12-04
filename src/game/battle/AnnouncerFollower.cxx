#include "game/battle/AnnouncerFollower.hxx"

#include <cassert>

namespace sfxt::game {

void AnnouncerFollower::BeginBattle() {
	EndBattle();
	asked_ = played_ = Asked{};
	slots_.fill(Asked{});
	tally_ = Tally{};
}

void AnnouncerFollower::EndBattle() {
	announcer_ = nullptr;
	dirty_ = false;
}

void AnnouncerFollower::Save(int slot) {
	assert(slot >= 0 && slot < kSlots);
	slots_[slot] = asked_;
}

void AnnouncerFollower::Restore(int slot) {
	assert(slot >= 0 && slot < kSlots);
	asked_ = slots_[slot];
	dirty_ = true;
}

HudChange AnnouncerFollower::OnRequest(void* announcer, int id, bool replaying) {
	if (!announcer_) announcer_ = announcer;
	else if (announcer != announcer_) return HudChange::RunGame;
	asked_ = Asked{asked_.count + 1, id};
	if (replaying) {
		++tally_.absorbed;
		return HudChange::Absorb;
	}
	played_ = asked_;
	++tally_.played;
	return HudChange::RunGame;
}

// The one showing stays; one the shown frames did not have plays now (up to the rollback's depth late); one the
// simulation took back is cleared.
void AnnouncerFollower::AfterFrame() {
	if (!dirty_) return; // the game's own requests keep the movie and the cache together
	dirty_ = false;
	if (!announcer_ || asked_ == played_) return;
	if (asked_.count < played_.count) {
		engine_->ClearAnnouncer(announcer_);
		++tally_.cleared;
	} else {
		engine_->Announce(announcer_, asked_.id);
		++tally_.late;
	}
	played_ = asked_;
}

} // namespace sfxt::game
