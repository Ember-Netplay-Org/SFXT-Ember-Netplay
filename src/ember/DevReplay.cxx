// A developer's replay (DevReplay.hxx).
#include "ember/DevReplay.hxx"

#include "ember/RoomBattle.hxx"
#include "netplay/LateInputs.hxx"
#include "sfxt/Sfxt.hxx"

#include "platform/Utf8.hxx"
#include "sf4e/sf4e__NetplayFacade.hxx"

#include <charconv>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace sfxte {

namespace {

struct DevReplayChoice {
	std::string path;             // UTF-8
	sfxt::netplay::LateSide late; // on time unless the switch names a late side
};

// The switch's value read, or none when it is empty or its late part is not p1:<n> / p2:<n> (the range is the seat's to
// refuse).
std::optional<DevReplayChoice> ReadDevReplay(std::string_view value)
{
	if (value.empty()) return std::nullopt;
	const std::size_t comma = value.rfind(',');
	if (comma == std::string_view::npos) return DevReplayChoice{std::string(value), {}};
	// ",p<side>:<frames>"
	const std::string_view late = value.substr(comma + 1);
	if (late.size() < 4 || late[0] != 'p' || (late[1] != '1' && late[1] != '2') || late[2] != ':') return std::nullopt;
	int frames = 0;
	const std::string_view count = late.substr(3);
	const auto [end, error] = std::from_chars(count.data(), count.data() + count.size(), frames);
	if (error != std::errc{} || end != count.data() + count.size()) return std::nullopt;
	return DevReplayChoice{std::string(value.substr(0, comma)), sfxt::netplay::LateSide{late[1] - '1', frames}};
}

} // namespace

void TickDevReplay()
{
	static const char* setting = std::getenv("SFXT_DEV_REPLAY");
	static const std::optional<DevReplayChoice> choice = ReadDevReplay(setting ? setting : "");
	enum class Step { Start, Playing, Done };
	static Step step = setting && *setting ? Step::Start : Step::Done;
	if (step == Step::Done) return;
	if (!choice) {
		sfxt::Log("dev replay: SFXT_DEV_REPLAY=%s is not <path>[,p1:<n>|,p2:<n>]: nothing played", setting);
		step = Step::Done;
		return;
	}
	ReplayPlayback& playback = RoomBattles().Playback();
	if (step == Step::Playing) {
		if (const std::optional<ReplayPlayback::Played> played = playback.TakePlayed()) {
			sfxt::Log("dev replay: over at frame %d, %s", played->frames, played->apartFrom ? "apart from its recording" : "as recorded");
			step = Step::Done;
		}
		return;
	}
	const std::shared_ptr<const sf4e::NetplayFacade::RuntimeSnapshot> snapshot = sf4e::NetplayFacade::GetRuntimeSnapshotShared();
	if (!playback.Ready() || !snapshot || !snapshot->atMainMenu || snapshot->session.room != sf4e::netplay::RoomState::Idle) return;
	sfxt::Log("dev replay: %s, P%d's inputs %d frame(s) late", choice->path.c_str(), choice->late.side + 1, choice->late.frames);
	const bool started = !playback.Play(std::filesystem::path(sf4e::platform::Utf8ToWide(choice->path.c_str())), choice->late);
	step = started ? Step::Playing : Step::Done;
}

} // namespace sfxte
