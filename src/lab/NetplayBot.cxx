#include "lab/NetplayBot.hxx"

#include <array>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <string_view>

#include "battle/NetplayBattle.hxx"
#include "lab/LabBot.hxx"

namespace sfxt::lab {

namespace {

// The bot's output for session frame F is its (F + 1)-th: the same on every copy with the same switch, however often a
// copy asks for one frame. Battle n of the process plays the seed moved on by n - 1 steps (as the synctest's MATCHES=n).
class BotPads final : public battle::PadSource {
public:
	BotPads(BotProfile profile, std::uint32_t seed) : profile_(profile), seed_(seed), bot_(profile, seed) {}
	std::uint16_t PadFor(int side, int frame) override {
		if (frame < asked_) bot_ = LabBot(profile_, seed_ + ++battles_ * LabBot::kBattleSeedStep), pads_ = {};
		asked_ = frame;
		while (static_cast<std::int64_t>(bot_.Frame()) <= frame) pads_ = bot_.Next();
		return pads_[static_cast<std::size_t>(side)];
	}

private:
	BotProfile profile_;
	std::uint32_t seed_;
	LabBot bot_;
	std::array<std::uint16_t, LabBot::kSlots> pads_{};
	int asked_ = -1;
	std::uint32_t battles_ = 0;
};

} // namespace

battle::PadSource* NetplayBotFromSwitch(const char* value, std::string* why) {
	if (!value || !*value) return nullptr;
	const std::string_view text(value);
	const std::size_t comma = text.find(',');
	const std::optional<BotProfile> profile = ParseBotProfile(text.substr(0, comma));
	if (!profile) {
		*why = "SFXT_NETPLAY_BOT names no bot profile: " + std::string(text);
		return nullptr;
	}
	const std::uint32_t seed = comma == std::string_view::npos ? 1u : static_cast<std::uint32_t>(std::strtoul(value + comma + 1, nullptr, 0));
	static std::optional<BotPads> bot;
	bot.emplace(*profile, seed);
	return &*bot;
}

} // namespace sfxt::lab
