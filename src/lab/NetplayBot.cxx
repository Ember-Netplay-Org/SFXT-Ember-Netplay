#include "lab/NetplayBot.hxx"

#include <cstdlib>
#include <optional>
#include <string_view>

#include "battle/NetplayBattle.hxx"
#include "lab/LabBot.hxx"

namespace sfxt::lab {

namespace {

class BotPads final : public battle::PadSource {
public:
	BotPads(BotProfile profile, std::uint32_t seed) : bot_(profile, seed) {}
	std::uint16_t Next(int side) override { return bot_.Next()[static_cast<std::size_t>(side)]; }

private:
	LabBot bot_;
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
