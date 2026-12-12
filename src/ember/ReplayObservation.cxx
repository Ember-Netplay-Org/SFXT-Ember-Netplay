// The replay's frame meter: the same measurements as a Training battle's, without taking over Training's lab or
// dummy (ReplayObservation).
#include "ember/SfxtReplays.hxx"
#include "ember/RoomBattle.hxx"
#include "ember/ReplayInputs.hxx"
#include "ember/SfxtMeterSample.hxx"
#include "ui/TrainingPanel.hxx"
#include "ui/FrameMeterWindow.hxx"

#include <optional>

namespace sfxte {

namespace {

namespace training = sf4e::training;
namespace game = sfxt::game;

// Takeover needs facing even without the optional meter. Read the fighters once per new replay frame.
class ReplayObservation {
public:
	explicit ReplayObservation(const game::BattleAddresses& addresses) : reader_(addresses) {}
	void Update(void* system, ReplayPlayback& playback)
	{
		auto& controls = playback.Controls();
		const int frame = playback.Session().Frame();
		if (!frame || frame == last_) return;
		const auto fighters = reader_.Read(system);
		controls.Facing(fighters.sides[0].facingLeft);
		last_ = frame;
		if (!controls.View().meter) return;
		// A seek, or re-enabling the meter after a gap, starts a fresh measurement.
		if (frame != measured_ + 1) {
			meter_ = {};
			feed_ = {};
		}
		measured_ = frame;
		ConfigureMeter(meter_, sf4e::ui::TrainingMeterOptions());
		auto samples = feed_.Feed(fighters);
		const auto& inputs = playback.Session().LastInputs();
		for (int side = 0; side < 2; ++side)
			samples[side].input = sf4e::replayinputs::PadWord(replays::ReplayButtons(inputs.machine[side].pad[0]));
		meter_.Observe(frame, samples);
	}
	const training::MeterView& View() const { return meter_.View(); }
private:
	game::FighterReader reader_;
	training::FrameMeter meter_;
	MeterFeed feed_;
	int last_ = 0, measured_ = 0;
};

std::optional<ReplayObservation> s_replay;

} // namespace

void ObserveReplay(void* system, const sfxt::game::BattleAddresses& addresses)
{
	auto& playback = RoomBattles().Playback();
	if (!playback.Stoppable()) {
		s_replay.reset();
		return;
	}
	if (!s_replay) s_replay.emplace(addresses);
	s_replay->Update(system, playback);
}

void DrawReplayMeter()
{
	if (!s_replay) return;
	const auto options = sf4e::ui::TrainingMeterOptions();
	const float scale = sf4e::ui::FrameMeterHudScale(options.size);
	const auto* viewport = ImGui::GetMainViewport();
	const float bottom = viewport->Pos.y + viewport->Size.y * sf4e::ui::TrainingMeterBottom();
	sf4e::ui::DrawFrameMeterWindow(s_replay->View(), scale, sf4e::ui::TrainingMeterWidth(scale), bottom, options);
}

} // namespace sfxte
