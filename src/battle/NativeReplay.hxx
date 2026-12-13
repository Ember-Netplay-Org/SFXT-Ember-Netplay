#pragma once

#include <span>

#include "battle/DirectorSlots.hxx"
#include "game/battle/PadIo.hxx"
#include "game/battle/ReplayIo.hxx"

namespace sfxt::battle {

// The archive has one clock across intros, rounds and rematches. ReplayIO has four
// tracks per round, starting at Ready. Only the director knows where Ready fell.
class NativeReplay final : public game::ReplayFeed {
public:
	NativeReplay(std::uint8_t* io, std::span<const netplay::FrameRecord> frames, DirectorSlots slots)
	    : io_(io), frames_(frames), slots_(slots) {}
	NativeReplay(const NativeReplay&) = delete;
	NativeReplay& operator=(const NativeReplay&) = delete;
	~NativeReplay() override;
	void BeginFrame(int frame, bool fight, std::optional<game::SlotPads> practice);
	bool Practicing() const { return practice_.has_value(); }
	int PlayingRound() const { return io_.PlayingRound(); }
	bool Restored(int round);
	bool Good() const { return good_ && (!fight_ || read_); }

private:
	std::optional<game::SlotPads> Prepare(unsigned cursor) override;
	bool Record(int round, unsigned cursor);

	game::ReplayIo io_;
	std::span<const netplay::FrameRecord> frames_;
	DirectorSlots slots_;
	int frame_ = 0, round_ = -1, origin_ = 0;
	unsigned length_ = 0, reads_ = 0;
	std::optional<game::SlotPads> practice_;
	bool fight_ = false, read_ = false, good_ = true;
};

} // namespace sfxt::battle
