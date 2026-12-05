// SFxT's Training under Ember's runtime (SfxtTraining.hxx).
#include "ember/SfxtTraining.hxx"

#include "ember/RoomLaunch.hxx"
#include "ember/SfxtCatalog.hxx"
#include "ember/SfxtSaveColours.hxx"
#include "ember/SfxtPickStore.hxx"
#include "ember/SfxtRoster.hxx"
#include "game/MenuFlow.hxx"
#include "sfxt/Sfxt.hxx"

#include "common/GameCatalog.hxx"
#include "common/Localization.hxx"
#include "common/RandomPool.hxx"
#include "sf4e/sf4e__NetplayFacade.hxx"
#include "training/TrainingSession.hxx"

#include <atomic>
#include <mutex>

namespace sfxte {

namespace {

namespace facade = sf4e::NetplayFacade;

std::mutex s_mutex;
sf4e::training::CallControl s_call; // the room's call owner's, as last set (SetCall)
TrainingView s_view;                 // as TrainingFrame last published it
std::atomic<bool> s_selectRequested{false};
std::atomic<bool> s_roomReturn{false};

// Game thread only: the Training battle followed for the room's call (the library's follower), the dummy's action every
// launch sets (SetTrainingDummy), and the notice an armed launch shows when the game does not take it (Launch's `notice`).
sf4e::training::CallFollower s_follower;
std::optional<sfxt::game::DummyAction> s_dummyAction;
const char* s_armedNotice = nullptr;

void Publish(const TrainingView& view)
{
	std::lock_guard lock(s_mutex);
	s_view = view;
}

// The stage Training plays: the player's choice, or the catalog's draw for a Random choice (all floors), as a room's
// match resolves it, with the game's random source.
std::int64_t PlayedStage(std::int64_t choice)
{
	static const sf4e::selection::RandomPool kNoPool;
	return ember::Catalog().resolveStage(static_cast<int>(choice), ember::game::Game().state.Random(), kNoPool, nullptr, {});
}

// A team with its custom colours and gem units from this player's save, as a seat would carry it to a match.
picks::SeatTeam SeatOf(const picks::SfxtTeam& team)
{
	const sf4e::selection::Pick pick = picks::ToPick(team);
	return picks::FromSeat(pick, costumes::PayloadFor(pick));
}

// The game's Training with the stored picks: the player's team (side 1) against the dummy's.
void Launch(const char* why, const char* notice)
{
	const PlayerPick& player = CurrentPick(Whose::Player);
	const PlayerPick& dummy = CurrentPick(Whose::Dummy);
	const int device = sfxt::game::MenuDevice();
	TrainingLaunchOrWhy built = TrainingLaunchFrom(SeatOf(player.team), SeatOf(dummy.team), PlayedStage(player.stage), device < 0 ? 0 : device);
	std::string failure;
	if (auto* launch = std::get_if<sfxt::game::TrainingLaunch>(&built)) {
		launch->dummyAction = s_dummyAction;
		if (const std::optional<sfxt::game::TrainingRefusal> refusal = sfxt::game::ArmTraining(*launch)) failure = sfxt::game::Describe(*refusal);
		else s_armedNotice = notice;
	} else {
		failure = std::get<std::string>(built);
	}
	if (failure.empty()) return;
	sfxt::Log("training: %s could not start Training: %s", why, failure.c_str());
	facade::PushAlert(sf4e::loc::T(notice), sf4e::NoticeSeverity::Warning);
}

// An armed launch enters Training once the main menu is free; the player hears when the game did not take it.
void PumpLaunch()
{
	const sfxt::game::TrainingArm::Step step = sfxt::game::PumpTraining();
	// Taken by its battle: no notice is owed.
	if (step != sfxt::game::TrainingArm::Step::GaveUp && !sfxt::game::TrainingLaunchArmed()) s_armedNotice = nullptr;
	if (step != sfxt::game::TrainingArm::Step::GaveUp || !s_armedNotice) return;
	sfxt::Log("training: the game did not take the Training launch: %s", sfxt::game::Describe(sfxt::game::TrainingRefusal::NotEntered));
	facade::PushAlert(sf4e::loc::T(s_armedNotice), sf4e::NoticeSeverity::Warning);
	s_armedNotice = nullptr;
}

class SfxtTraining final : public ember::game::Training {
public:
	// From Home (no room): Ember's Training select, where the dummy is chosen. From a room: the battle at once, with the
	// room's pick and the last dummy; the room stays joined.
	void Request(const sf4e::netplay::Generation&) override
	{
		const auto snapshot = facade::GetRuntimeSnapshotShared();
		if (!snapshot || snapshot->session.room == sf4e::netplay::RoomState::Idle) {
			sfxt::Log("training: Home's Training: Ember's Training select");
			s_selectRequested = true;
			return;
		}
		Launch("a room's Wait in Training", "room.training.unavailable");
	}
	bool ControlsAvailable() override { return ReadTrainingView().available; }
	// SFxT Ember has no Practice rooms.
	bool MatchPracticeActive() override { return false; }
	sf4e::training::Place ReadPlace() override
	{
		sf4e::training::Place place;
		const TrainingView view = ReadTrainingView();
		if (view.available) place.generation = view.generation;
		return place;
	}
	void SetCall(const sf4e::training::CallControl& call) override
	{
		std::lock_guard lock(s_mutex);
		s_call = call;
	}
	// Nothing of SFxT's Training is captured: the capture is SF4's combo check's, which SFxT's lab does not offer.
	void StopCapture() override {}
};

SfxtTraining s_training;

} // namespace

ember::game::Training& SfxtTrainingService()
{
	return s_training;
}

void TrainingFrame()
{
	PumpLaunch();
	if (sfxt::game::TakeTrainingSelectAgain()) s_selectRequested = true;
	const sfxt::game::TrainingFollow::View now = sfxt::game::TrainingNow();
	sf4e::training::CallControl call;
	{
		std::lock_guard lock(s_mutex);
		call = s_call;
	}
	// The pause menu's Main Menu, asked for by Ember instead of the player, and only while the battle steps: a battle
	// under the game's pause menu is waited for.
	const auto events = s_follower.Frame({now.running, now.generation, now.stepped}, call, [] { return sfxt::game::LeaveTraining(); });
	const auto battle = static_cast<unsigned long long>(events.battle);
	if (events.closed) sfxt::Log("training: battle %llu is no longer running%s", battle, events.closedLeaving ? " (it was told to leave)" : "");
	if (events.opened) sfxt::Log("training: battle %llu runs", battle);
	if (events.counting)
		sfxt::Log("training: leaving for the main menu in %d frames for call %llu; no challenger call (no SFxT sound for it)",
			sf4e::training::CallFollower::LeaveFrames, static_cast<unsigned long long>(events.call));
	if (events.told || events.refused)
		sfxt::Log("training: battle %llu %s", battle, events.told ? "told to leave for the main menu" : "could not be told to leave");
	Publish(s_follower.Now());
}

TrainingView ReadTrainingView()
{
	std::lock_guard lock(s_mutex);
	return s_view;
}

bool LeaveTrainingToRoom()
{
	if (!s_follower.ReturnToRoom()) return false;
	s_roomReturn = true;
	sfxt::Log("training: back to the room (F10)");
	return true;
}

TrainingShellOpen TakeTrainingShellOpen()
{
	if (s_selectRequested.exchange(false)) return TrainingShellOpen::Select;
	if (s_roomReturn.exchange(false)) return TrainingShellOpen::Room;
	return TrainingShellOpen::None;
}

void StartTrainingFromSelect()
{
	Launch("Training select's Start", "home.training_unavailable");
}

void SetTrainingDummy(std::optional<sfxt::game::DummyAction> action)
{
	s_dummyAction = action;
	sfxt::Log("training: the dummy starts each battle %s", action ? sfxt::game::Describe(*action) : "as the game has it");
}

} // namespace sfxte
