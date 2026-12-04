// Ember's frame meter over SFxT's Training (SfxtFrameMeter.hxx).
#include "ember/SfxtFrameMeter.hxx"

#include "ember/SfxtMeterSample.hxx"

#include "game/BattleDriver.hxx"
#include "game/TrainingMode.hxx"
#include "sfxt/Sfxt.hxx"

#include "netplay/SettingsStore.hxx"
#include "ui/FrameMeterWindow.hxx"
#include "ui/TrainingHudLayout.hxx"
#include "ui/TrainingPanel.hxx"

#include <imgui.h>

#include <memory>
#include <optional>
#include <variant>

namespace sfxte {

namespace {

namespace training = sf4e::training;

// The Training battle the meter follows and the meter. Game thread.
struct Followed {
	std::uint64_t generation = 0;
	training::FrameMeter meter;
	MeterFeed feed;
	int tick = 0;
};

struct Meter {
	std::optional<sfxt::game::FighterReader> reader;
	std::unique_ptr<Followed> followed;
	bool hud = true; // F5
};
Meter s_meter;

// After every battle update (game::SetUpdateWatch): the one follower of the Training battle.
void AfterUpdate(void* system) {
	const sfxt::game::TrainingFollow::View battle = sfxt::game::TrainingNow();
	if (!battle.running) {
		s_meter.followed.reset();
		return;
	}
	if (!s_meter.followed || s_meter.followed->generation != battle.generation) {
		s_meter.followed = std::make_unique<Followed>();
		s_meter.followed->generation = battle.generation;
		sfxt::Log("frame meter: Training battle %llu followed", static_cast<unsigned long long>(battle.generation));
	}
	Followed& followed = *s_meter.followed;
	const training::MeterOptions options = sf4e::ui::TrainingMeterOptions();
	followed.meter.SetHistory(static_cast<std::size_t>(options.history));
	followed.meter.SetContinuous(options.continuous);
	followed.meter.SetProximityGuard(options.proximityGuard);
	const std::array<sfxt::game::FighterFrame, 2> fighters = s_meter.reader->Read(system);
	for (const MeterPair& samples : followed.feed.Feed(fighters)) followed.meter.Observe(++followed.tick, samples);
}

} // namespace

void InstallFrameMeter() {
	const sfxt::game::DetectResult build = sfxt::game::Detect(sfxt::game::MainImage());
	const auto* exe = std::get_if<sfxt::game::ExeBuild>(&build);
	if (!exe) {
		sfxt::Log("frame meter: not installed (%s)", sfxt::game::Describe(std::get<sfxt::game::DetectError>(build)));
		return;
	}
	s_meter.reader.emplace(*sfxt::game::BattleAddressesFor(*exe));
	// The meter's options in SFxT Ember's settings folder, as SF4 and SFV Ember keep them (training.json).
	sf4e::ui::SetTrainingDirectory(sf4e::netplay::SettingsStore::DefaultDirectory());
	sfxt::game::SetUpdateWatch(&AfterUpdate);
}

void DrawFrameMeter(bool shown) {
	if (shown && ImGui::IsKeyPressed(ImGuiKey_F5, false)) s_meter.hud = !s_meter.hud;
	if (!shown || !s_meter.hud || !s_meter.followed) return;
	const ImGuiViewport* vp = ImGui::GetMainViewport();
	const float hudScale = sf4e::ui::TrainingHudScale();
	sf4e::ui::DrawFrameMeterWindow(s_meter.followed->meter.View(), hudScale, sf4e::ui::TrainingMeterWidth(hudScale),
		vp->Pos.y + vp->Size.y * sf4e::ui::TrainingMeterBottom(), sf4e::ui::TrainingMeterOptions());
}

} // namespace sfxte
