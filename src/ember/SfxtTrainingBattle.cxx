// One Training battle as Ember follows it (SfxtTrainingBattle.hxx).
#include "ember/SfxtTrainingBattle.hxx"

#include "ember/SfxtHitboxes.hxx"
#include "ember/RoomBattle.hxx"
#include "ember/ReplayInputs.hxx"
#include "ui/FrameMeterWindow.hxx"
#include "ember/SfxtMeterSample.hxx"
#include "ember/SfxtTrainingLab.hxx"

#include "game/BattleDriver.hxx"
#include "game/TrainingMode.hxx"
#include "game/TrainingPads.hxx"
#include "sfxt/Sfxt.hxx"

#include "training/FrameMeter.hxx"
#include "training/HitBoxes.hxx"
#include "ui/HitboxOverlay.hxx"
#include "ui/TrainingPanel.hxx"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <variant>

namespace sfxte {

namespace {

namespace training = sf4e::training;
namespace game = sfxt::game;

// The log of what the meter measured, its own evidence (as SFV Ember's SfvFrameMeter keeps it): each move once it is
// over (its startup, active and recovery as the bars count them), each exchange's advantage, each side's first script
// read in a battle with its attack boxes, and the first projectiles of each side with their owner.
class MeterLog {
public:
	void Note(const training::MeterView& view, const game::FighterFrames& fighters, const ProjectilesOut& out);

private:
	std::array<bool, 2> moving_{};
	std::array<int, 2> moveScript_{{-1, -1}};
	std::array<bool, 2> scriptSeen_{};
	bool measured_ = false, invalid_ = false;
	static constexpr int kLoggedProjectiles = 5;
	std::array<int, 2> projectilesOut_{};
};

void MeterLog::Note(const training::MeterView& view, const game::FighterFrames& fighters, const ProjectilesOut& out) {
	for (int side = 0; side < 2; ++side) {
		const auto& move = view.moves[side];
		const game::ActionFrame& script = fighters.sides[side].move;
		if (move.live && !moving_[side]) moveScript_[side] = view.current[side].action;
		if (moving_[side] && !move.live && move.seen)
			sfxt::Log("frame meter: P%d's script %d: startup %d, active %d, recovery %d", side + 1, moveScript_[side], view.startupFrames[side],
				move.active, move.recovery);
		moving_[side] = move.live;
		if (!scriptSeen_[side] && fighters.sides[side].valid) {
			scriptSeen_[side] = true;
			std::string boxes;
			for (const game::ActionWindow& window : script.script.attacks) boxes += " [" + std::to_string(window.start) + "," + std::to_string(window.end) + ")";
			sfxt::Log("frame meter: P%d's script %s: number %d, frame %.2f, interrupt %d, total %d, attack boxes%s", side + 1,
				script.valid ? "read" : "NOT read", script.action, script.frame, script.script.interrupt, script.script.total,
				boxes.empty() ? " none" : boxes.c_str());
		}
		if (out[side] && ++projectilesOut_[side] <= kLoggedProjectiles) {
			std::string owners;
			for (const game::ProjectileFrame& projectile : fighters.projectiles) owners += " " + std::to_string(static_cast<int>(projectile.owner));
			sfxt::Log("frame meter: P%d's projectile came out; P%d in %s, script %d frame %.0f; owners of the %zu with a script:%s", side + 1,
				2 - side, fighters.sides[1 - side].valid ? game::Describe(fighters.sides[1 - side].state) : "not read",
				fighters.sides[1 - side].move.action, fighters.sides[1 - side].move.frame, fighters.projectiles.size(), owners.c_str());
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
			fighters.sides[0].valid ? game::Describe(fighters.sides[0].state) : "not read", fighters.sides[0].move.action,
			fighters.sides[1].valid ? game::Describe(fighters.sides[1].state) : "not read", fighters.sides[1].move.action);
	invalid_ = invalid;
	measured_ = reading.valid;
}

void ConfigureMeter(training::FrameMeter& meter, const training::MeterOptions& options)
{
	meter.SetHistory(static_cast<std::size_t>(options.history));
	meter.SetContinuous(options.continuous);
	meter.SetProximityGuard(options.proximityGuard);
}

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

// One Training battle, including the lab and its dummy.
class TrainingBattle {
public:
	TrainingBattle(std::uint64_t generation, const game::BattleAddresses& addresses)
		: generation_(generation), reader_(addresses), lab_(generation) {}
	std::uint64_t Generation() const { return generation_; }

	void AfterUpdate(void* system) {
		const training::MeterOptions options = sf4e::ui::TrainingMeterOptions();
		ConfigureMeter(meter_, options);
		const game::FighterFrames fighters = reader_.Read(system);
		MeterPair samples = feed_.Feed(fighters);
		// Each side's input as the battle took it, for the classic meter's lanes.
		for (int side = 0; side < 2; ++side) samples[side].input = lab_.Inputs()[side] & training::FightButtons;
		meter_.Observe(++tick_, samples);
		log_.Note(meter_.View(), fighters, feed_.ProjectilesCameOut());
		// The hitbox viewer reads the same frame's boxes, while it is on.
		boxes_ = options.hitboxes ? HitboxesOf(fighters) : training::BoxView{};
		lab_.AfterUpdate(system, samples, fighters, meter_.View());
	}
	// An update under the game's pause menu: the battle updates with its fighters held, so it is no frame of the fight
	// (nothing is read, measured or played); the lab takes the controls' commands.
	void Held() { lab_.Held(meter_.View()); }
	void OnPads(game::PadWords& words) { lab_.OnPads(words); }
	// It no longer runs but still updates (it leaves): the dummy's control goes back to it.
	void Leave() { lab_.Leave(); }
	// It is gone (another one runs): nothing of it is written.
	void Drop() { lab_.Drop(); }
	const training::BoxView& Boxes() const { return boxes_; }

private:
	std::uint64_t generation_;
	game::FighterReader reader_;
	training::FrameMeter meter_;
	MeterFeed feed_;
	MeterLog log_;
	int tick_ = 0;
	training::BoxView boxes_;
	TrainingLab lab_;
};

struct Followed {
	const game::BattleAddresses* addresses = nullptr;
	std::unique_ptr<TrainingBattle> battle;
	std::optional<ReplayObservation> replay;
};
Followed s_followed;

// After every battle update (game::SetUpdateWatch): the Training battle that runs, made when a new one is seen; an update
// under the game's pause menu is a held one.
void AfterUpdate(void* system) {
	auto& playback = RoomBattles().Playback();
	if (playback.Stoppable()) {
		if (!s_followed.replay) s_followed.replay.emplace(*s_followed.addresses);
		s_followed.replay->Update(system, playback);
	} else {
		s_followed.replay.reset();
	}
	const game::TrainingFollow::View now = game::TrainingNow();
	if (!now.running) {
		if (s_followed.battle) s_followed.battle->Leave();
		s_followed.battle.reset();
		return;
	}
	if (!s_followed.battle || s_followed.battle->Generation() != now.generation) {
		if (s_followed.battle) s_followed.battle->Drop();
		s_followed.battle = std::make_unique<TrainingBattle>(now.generation, *s_followed.addresses);
		sfxt::Log("frame meter: Training battle %llu followed", static_cast<unsigned long long>(now.generation));
	}
	if (now.menuOpen) s_followed.battle->Held();
	else s_followed.battle->AfterUpdate(system);
}

// Each frame's pad words of an offline battle (game::TrainingPads): the followed battle's, while it runs and the game's
// pause menu is closed.
void OnPads(game::PadWords& words) {
	const game::TrainingFollow::View now = game::TrainingNow();
	if (s_followed.battle && now.running && !now.menuOpen && s_followed.battle->Generation() == now.generation)
		s_followed.battle->OnPads(words);
}

} // namespace

void InstallTrainingBattle() {
	const game::DetectResult& build = game::RunningExe();
	const auto* exe = std::get_if<game::ExeBuild>(&build);
	if (!exe) {
		sfxt::Log("training battle: not followed (%s)", game::Describe(std::get<game::DetectError>(build)));
		return;
	}
	s_followed.addresses = game::BattleAddressesFor(*exe);
	game::SetUpdateWatch(&AfterUpdate);
	game::SetPadsOwner(&OnPads);
}

void DrawReplayMeter()
{
	if (!s_followed.replay) return;
	const auto options = sf4e::ui::TrainingMeterOptions();
	const float scale = sf4e::ui::FrameMeterHudScale(options.size);
	const auto* viewport = ImGui::GetMainViewport();
	const float bottom = viewport->Pos.y + viewport->Size.y * (std::min)(.92f, sf4e::ui::TrainingMeterBottom());
	sf4e::ui::DrawFrameMeterWindow(s_followed.replay->View(), scale, sf4e::ui::TrainingMeterWidth(scale), bottom, options);
}

void DrawTrainingBoxes() {
	if (s_followed.battle) sf4e::ui::DrawHitboxOverlay(s_followed.battle->Boxes(), sf4e::ui::HitboxOverlayParts{});
}

} // namespace sfxte
