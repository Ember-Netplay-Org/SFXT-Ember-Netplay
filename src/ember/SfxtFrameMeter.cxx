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

#include <array>
#include <memory>
#include <string>
#include <optional>
#include <variant>

namespace sfxte {

namespace {

namespace training = sf4e::training;

// The log of what the meter measured, its own evidence (as SFV Ember's SfvFrameMeter keeps it): each move once it is
// over (its startup, active and recovery as the bars count them), each exchange's advantage, and each side's first
// script read in a battle with its attack boxes.
class MeterLog {
public:
	void Note(const training::MeterView& view, const sfxt::game::FighterFrames& fighters);

private:
	std::array<bool, 2> moving_{};
	std::array<int, 2> moveScript_{{-1, -1}};
	std::array<bool, 2> scriptSeen_{};
	bool measured_ = false, invalid_ = false;
};

void MeterLog::Note(const training::MeterView& view, const sfxt::game::FighterFrames& fighters) {
	for (int side = 0; side < 2; ++side) {
		const auto& move = view.moves[side];
		const sfxt::game::ActionFrame& script = fighters.sides[side].move;
		if (move.live && !moving_[side]) moveScript_[side] = view.current[side].action;
		if (moving_[side] && !move.live && move.seen)
			sfxt::Log("frame meter: P%d's script %d: startup %d, active %d, recovery %d", side + 1, moveScript_[side], view.startupFrames[side],
				move.active, move.recovery);
		moving_[side] = move.live;
		if (!scriptSeen_[side] && fighters.sides[side].valid) {
			scriptSeen_[side] = true;
			std::string boxes;
			for (const sfxt::game::ActionWindow& window : script.script.attacks) boxes += " [" + std::to_string(window.start) + "," + std::to_string(window.end) + ")";
			sfxt::Log("frame meter: P%d's script %s: number %d, frame %.2f, interrupt %d, total %d, attack boxes%s", side + 1,
				script.valid ? "read" : "NOT read", script.action, script.frame, script.script.interrupt, script.script.total,
				boxes.empty() ? " none" : boxes.c_str());
		}
	}
	const auto& reading = view.advantage;
	if (reading.valid && !measured_)
		sfxt::Log("frame meter: P%d's %s: P1 %+d, P2 %+d%s", reading.attacker + 1, reading.blocked ? "block" : "hit", reading.frames[0],
			reading.frames[1], reading.knockdown ? ", knockdown" : "");
	// The reason the HUD shows "invalid sample": a fighter not read, or in a state the meter cannot measure.
	const bool invalid = !reading.valid && reading.unavailable == training::MeasurementUnavailable::InvalidSample;
	if (invalid && !invalid_)
		sfxt::Log("frame meter: advantage unavailable (invalid sample): P1 %s script %d, P2 %s script %d",
			fighters.sides[0].valid ? sfxt::game::Describe(fighters.sides[0].state) : "not read", fighters.sides[0].move.action,
			fighters.sides[1].valid ? sfxt::game::Describe(fighters.sides[1].state) : "not read", fighters.sides[1].move.action);
	invalid_ = invalid;
	measured_ = reading.valid;
}

// The Training battle the meter follows and the meter. Game thread.
struct Followed {
	std::uint64_t generation = 0;
	training::FrameMeter meter;
	MeterFeed feed;
	MeterLog log;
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
		s_meter.reader->Forget();
		sfxt::Log("frame meter: Training battle %llu followed", static_cast<unsigned long long>(battle.generation));
	}
	Followed& followed = *s_meter.followed;
	const training::MeterOptions options = sf4e::ui::TrainingMeterOptions();
	followed.meter.SetHistory(static_cast<std::size_t>(options.history));
	followed.meter.SetContinuous(options.continuous);
	followed.meter.SetProximityGuard(options.proximityGuard);
	const sfxt::game::FighterFrames fighters = s_meter.reader->Read(system);
	followed.meter.Observe(++followed.tick, followed.feed.Feed(fighters));
	followed.log.Note(followed.meter.View(), fighters);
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
