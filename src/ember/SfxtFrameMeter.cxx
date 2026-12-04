// Ember's frame meter over SFxT's Training (SfxtFrameMeter.hxx).
#include "ember/SfxtFrameMeter.hxx"

#include "ember/SfxtHitboxes.hxx"
#include "ember/SfxtMeterSample.hxx"
#include "ember/SfxtTrainingLab.hxx"

#include "game/BattleDriver.hxx"
#include "game/TrainingMode.hxx"
#include "sfxt/Sfxt.hxx"

#include "ui/TrainingPanel.hxx"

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
	void Note(const training::MeterView& view, const sfxt::game::FighterFrames& fighters, const ProjectilesOut& out);

private:
	std::array<bool, 2> moving_{};
	std::array<int, 2> moveScript_{{-1, -1}};
	std::array<bool, 2> scriptSeen_{};
	bool measured_ = false, invalid_ = false;
	// The projectiles that came out, the first few of each side in each battle logged.
	static constexpr int kLoggedProjectiles = 5;
	std::array<int, 2> projectilesOut_{};
};

void MeterLog::Note(const training::MeterView& view, const sfxt::game::FighterFrames& fighters, const ProjectilesOut& out) {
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
	for (int side = 0; side < 2; ++side) {
		if (!out[side] || ++projectilesOut_[side] > kLoggedProjectiles) continue;
		std::string owners;
		for (const sfxt::game::ProjectileFrame& projectile : fighters.projectiles) owners += " " + std::to_string(static_cast<int>(projectile.owner));
		const sfxt::game::FighterFrame& other = fighters.sides[1 - side];
		sfxt::Log("frame meter: P%d's projectile came out; P%d in %s, script %d frame %.0f; owners of the %zu with a script:%s", side + 1,
			2 - side, other.valid ? sfxt::game::Describe(other.state) : "not read", other.move.action, other.move.frame,
			fighters.projectiles.size(), owners.c_str());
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
};
Meter s_meter;

// After every battle update (game::SetUpdateWatch): the one follower of the Training battle.
void AfterUpdate(void* system) {
	const sfxt::game::TrainingFollow::View battle = sfxt::game::TrainingNow();
	if (!battle.running) {
		s_meter.followed.reset();
		CloseTrainingLab(); // the battle still updates (it leaves): the dummy's control goes back to it
		ForgetHitboxes();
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
	MeterPair samples = followed.feed.Feed(fighters);
	// Each side's input as the battle took it, for the classic meter's lanes.
	const std::array<unsigned, 2> inputs = TrainingLabInputs();
	for (int side = 0; side < 2; ++side) samples[side].input = inputs[side] & training::FightButtons;
	followed.meter.Observe(++followed.tick, samples);
	followed.log.Note(followed.meter.View(), fighters, followed.feed.ProjectilesCameOut());
	// The hitbox viewer reads the same frame's boxes, while it is on.
	if (options.hitboxes) ReadHitboxes(fighters);
	else ForgetHitboxes();
	TrainingLabAfterUpdate(system, samples, fighters, followed.meter.View());
}

} // namespace

void InstallFrameMeter() {
	const sfxt::game::DetectResult& build = sfxt::game::RunningExe();
	const auto* exe = std::get_if<sfxt::game::ExeBuild>(&build);
	if (!exe) {
		sfxt::Log("frame meter: not installed (%s)", sfxt::game::Describe(std::get<sfxt::game::DetectError>(build)));
		return;
	}
	s_meter.reader.emplace(*sfxt::game::BattleAddressesFor(*exe));
	sfxt::game::SetUpdateWatch(&AfterUpdate);
}

} // namespace sfxte
