// Ember's frame meter over SFxT's Training (SfxtFrameMeter.hxx).
#include "ember/SfxtFrameMeter.hxx"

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
using sfxt::game::FighterState;
using Status = training::ActorStatus;

// The library's status of each state, and its posture: 0 standing, 1 crouching, 2 in the air, -1 none of them.
struct Seen {
	unsigned status;
	int posture;
};

Seen SeenOf(FighterState state) {
	switch (state) {
	case FighterState::Stand: return {Status::Stand, 0};
	case FighterState::Crouch: return {Status::Crouch, 1};
	case FighterState::StandToCrouch: return {Status::StandToCrouch, 1};
	case FighterState::CrouchToStand: return {Status::CrouchToStand, 0};
	case FighterState::Takeoff: return {Status::StandToJump, 2};
	case FighterState::Jump: return {Status::Jump, 2};
	case FighterState::Landing: return {Status::JumpToStand, 0};
	case FighterState::TurnStand: return {Status::TurnStand, 0};
	case FighterState::TurnCrouch: return {Status::TurnCrouch, 1};
	case FighterState::TurnWalk: return {Status::TurnWalk, 0};
	case FighterState::Forward: return {Status::Forward, 0};
	case FighterState::Backward: return {Status::Backward, 0};
	case FighterState::Dash: return {Status::FrontDash, 0};
	case FighterState::Backdash: return {Status::BackDash, 0};
	// The guard pose an attack coming near puts the fighter in (proximity guard); blockstun is its own state.
	case FighterState::GuardStand: return {Status::GuardStand, 0};
	case FighterState::GuardCrouch: return {Status::GuardCrouch, 1};
	case FighterState::Guard: return {Status::DamageGuard, -1};
	// Normals, specials, supers, a tag-in attack and Cross Assault alike.
	case FighterState::Skill:
	case FighterState::Assault:
	case FighterState::RingIn: return {Status::Skill, -1};
	case FighterState::Hit: return {Status::Damage, -1};
	case FighterState::Blow: return {Status::DamageBlow, -1};
	case FighterState::Bound: return {Status::Bound, -1};
	case FighterState::Down: return {Status::Down, -1};
	case FighterState::RiseNeutral:
	case FighterState::RiseForward:
	case FighterState::RiseBack: return {Status::Rise, -1};
	case FighterState::Sequence: return {Status::Sequence, -1};
	// Leaving the screen for the partner: nothing the meter measures.
	case FighterState::RingOut: return {~0u, -1};
	}
	return {~0u, -1};
}

// The Training battle the meter follows and the meter. Game thread.
struct Followed {
	std::uint64_t generation = 0;
	training::FrameMeter meter;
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
	followed.meter.Observe(++followed.tick, {MeterSample(fighters[0]), MeterSample(fighters[1])});
}

} // namespace

training::FighterSample MeterSample(const sfxt::game::FighterFrame& frame) {
	training::FighterSample sample;
	if (!frame.valid) return sample;
	const Seen seen = SeenOf(frame.state);
	sample.valid = true;
	sample.status = seen.status;
	sample.posture = seen.posture;
	sample.proximity = frame.state == FighterState::GuardStand || frame.state == FighterState::GuardCrouch;
	// Hitstop and the game's freezes stop the fighter's clock: no frame of it is counted as free.
	sample.hitStop = frame.frozen;
	sample.timeScale = frame.frozen ? 0.f : 1.f;
	// SFxT gives no count of frames until a fighter can act: free is a grounded free state, as the library reads it.
	sample.untilActionable = training::UntimedFrames;
	sample.basicActionInhibited = !training::GroundedRecoveryState(seen.status);
	return sample;
}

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
