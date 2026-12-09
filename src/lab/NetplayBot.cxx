#include "lab/NetplayBot.hxx"

#include <array>
#include <cassert>
#include <cstdint>
#include <memory>

#include "battle/NetplayBattle.hxx"
#include "lab/LabBot.hxx"

namespace sfxt::lab {

namespace {

// The bot's output for session frame F is its (F + 1)-th: the same on every copy with the same switch, however often a
// copy asks for one frame. Battle n of the process plays the seed moved on by n - 1 steps (as the synctest's MATCHES=n).
class BotPads final : public battle::PadSource {
public:
	BotPads(BotProfile profile, std::uint32_t seed) : profile_(profile), seed_(seed), bot_(profile, seed) {}
	void BeginBattle(game::SidePlayers sides) override {
		bot_ = LabBot(profile_, seed_ + battles_++ * LabBot::kBattleSeedStep, sides);
		pads_ = {};
		asked_ = -1;
	}
	std::uint16_t PadFor(int slot, int frame) override {
		assert(frame >= asked_ && "NetplayBot: a battle's frames never go back (BeginBattle starts the next)");
		asked_ = frame;
		while (static_cast<std::int64_t>(bot_.Frame()) <= frame) pads_ = bot_.Next();
		return pads_[static_cast<std::size_t>(slot)];
	}

private:
	BotProfile profile_;
	std::uint32_t seed_;
	LabBot bot_;
	std::array<std::uint16_t, LabBot::kMaxSlots> pads_{};
	int asked_ = -1;
	std::uint32_t battles_ = 0; // begun
};

} // namespace

std::unique_ptr<battle::PadSource> MakeNetplayBot(const BotChoice& choice) {
	return std::make_unique<BotPads>(choice.profile, choice.seed);
}

} // namespace sfxt::lab
