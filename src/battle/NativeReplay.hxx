#pragma once

#include "battle/DirectorSlots.hxx"
#include "game/TrainingPads.hxx"
#include "game/battle/ReplayIo.hxx"
#include "netplay/SessionSeat.hxx"

namespace sfxt::battle {

// The archive has one clock across intros, rounds and rematches. ReplayIO has four
// tracks per round, starting at Ready. Only the director knows where Ready fell.
class NativeReplay final : public game::ReplayFeed {
public:
	NativeReplay(const std::uint8_t* io, const netplay::ReplaySeat& seat, DirectorSlots slots)
	    : io_(io), seat_(seat), slots_(slots) {}
	~NativeReplay() override;
	void BeginFrame(int frame, bool fight, const std::array<std::uint16_t, 4>& pads);
	bool Good() const { return good_ && (!fight_ || read_); }

private:
	void BeforeRead(unsigned cursor) override;
	void AfterRead(std::uint32_t* words) override;
	bool Record(int round, unsigned cursor);

	game::ReplayIo io_;
	const netplay::ReplaySeat& seat_;
	DirectorSlots slots_;
	int frame_ = 0, round_ = -1, origin_ = 0;
	unsigned length_ = 0, reads_ = 0;
	std::array<std::uint16_t, 4> practice_{};
	bool fight_ = false, read_ = false, good_ = true, playing_ = false;
};

} // namespace sfxt::battle
