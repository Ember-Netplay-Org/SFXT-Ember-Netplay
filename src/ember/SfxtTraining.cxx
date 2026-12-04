// SFxT's Training under Ember's runtime (SfxtTraining.hxx).
#include "ember/SfxtTraining.hxx"

#include "ember/RoomLaunch.hxx"
#include "ember/SfxtCatalog.hxx"
#include "ember/SfxtSaveColours.hxx"
#include "ember/SfxtPickStore.hxx"
#include "ember/SfxtRoster.hxx"
#include "game/MenuFlow.hxx"
#include "sfxt/Sfxt.hxx"

#include "common/Localization.hxx"
#include "sf4e/sf4e__NetplayFacade.hxx"
#include "training/TrainingSession.hxx"

#include <windows.h>
#include <bcrypt.h>

#include <atomic>
#include <mutex>

namespace sfxte {

namespace {

namespace facade = sf4e::NetplayFacade;

// SF4 and SFV Ember's count (SfvTraining.cxx kLeaveFrames): two seconds of the banner before the battle leaves.
constexpr int kLeaveFrames = 120;

std::mutex s_mutex;
sf4e::training::CallControl s_call; // the room's call owner's, as last set (SetCall)
TrainingView s_view;                 // as TrainingFrame last published it
std::atomic<bool> s_selectRequested{false};
std::atomic<bool> s_roomReturn{false};

// Game thread only: the Training battle followed, and its countdown.
std::uint64_t s_battle = 0;
bool s_leaving = false; // told to leave for the main menu
sf4e::training::LeaveCountdown s_countdown;
// The notice an armed launch shows when the game does not take it (Launch's `notice`).
const char* s_armedNotice = nullptr;

void Publish(const TrainingView& view)
{
	std::lock_guard lock(s_mutex);
	s_view = view;
}

unsigned Roll(unsigned bound)
{
	unsigned value = 0;
	BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(&value), sizeof value, BCRYPT_USE_SYSTEM_PREFERRED_RNG);
	return value % bound;
}

// The stage Training plays: the player's choice, or one of Versus's drawn for a Random choice.
std::int64_t PlayedStage(std::int64_t choice)
{
	if (choice != catalog::kRandomStage) return choice;
	const std::vector<std::int64_t>& stages = catalog::VersusStageChoices();
	return stages[Roll(static_cast<unsigned>(stages.size()))];
}

// A team with its custom colours from this player's save, as a seat would carry it to a match.
picks::SeatTeam SeatOf(const picks::SfxtTeam& team)
{
	const sf4e::selection::Pick pick = picks::ToPick(team);
	return picks::FromSeat(pick, costumes::PayloadFor(pick));
}

// The game's Training with the stored picks: the player's team (side 1) against the dummy's.
void Launch(const char* why, const char* notice, int dummyAction = sfxt::game::TrainingLaunch::kGameDummy)
{
	const PlayerPick& player = CurrentPick(Whose::Player);
	const PlayerPick& dummy = CurrentPick(Whose::Dummy);
	const int device = sfxt::game::MenuDevice();
	TrainingLaunchOrWhy built = TrainingLaunchFrom(SeatOf(player.team), SeatOf(dummy.team), PlayedStage(player.stage), device < 0 ? 0 : device);
	std::string failure;
	if (auto* launch = std::get_if<sfxt::game::TrainingLaunch>(&built)) {
		launch->dummyAction = dummyAction;
		sfxt::Log("training: %s: %s/%s, dummy %s/%s, on %s floor %d%s", why, launch->teams[0].point.code.data(), launch->teams[0].partner.code.data(),
			launch->teams[1].point.code.data(), launch->teams[1].partner.code.data(), launch->stage.data(),
			launch->floors.StartingFloor(), launch->floors.Change() ? " (floors change)" : "");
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
	if (sfxt::game::PumpTraining() != sfxt::game::TrainingArm::Step::GaveUp || !s_armedNotice) return;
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
	// Nothing of SFxT's Training is captured (no Ember lab over it yet).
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
	if (!now.running) {
		if (s_battle) sfxt::Log("training: battle %llu is no longer running%s", static_cast<unsigned long long>(s_battle), s_leaving ? " (it was told to leave)" : "");
		s_battle = 0;
		s_leaving = false;
		s_countdown.Reset();
		Publish({});
		return;
	}
	if (now.generation != s_battle) {
		s_battle = now.generation;
		s_leaving = false;
		s_countdown.Reset();
		sfxt::Log("training: battle %llu runs", static_cast<unsigned long long>(s_battle));
	}
	sf4e::training::CallControl call;
	{
		std::lock_guard lock(s_mutex);
		call = s_call;
	}
	if (!s_leaving) {
		if (s_countdown.Follow(call, s_battle, kLeaveFrames))
			sfxt::Log("training: leaving for the main menu in %d frames for call %llu; no challenger call (no SFxT sound for it)", kLeaveFrames,
				static_cast<unsigned long long>(call.call));
		// The pause menu's Main Menu, asked for by Ember instead of the player, and only while the battle steps: a battle
		// under the game's pause menu is waited for.
		if (s_countdown.Tick(now.stepped)) {
			s_leaving = sfxt::game::LeaveTraining();
			sfxt::Log("training: battle %llu %s", static_cast<unsigned long long>(s_battle),
				s_leaving ? "told to leave for the main menu" : "could not be told to leave");
		}
	}
	TrainingView view;
	view.available = !s_leaving;
	view.generation = s_battle;
	view.paused = !now.stepped;
	view.leavingIn = s_countdown.Left();
	view.leavingCall = s_countdown.Call();
	Publish(view);
}

TrainingView ReadTrainingView()
{
	std::lock_guard lock(s_mutex);
	return s_view;
}

bool LeaveTrainingToRoom()
{
	if (s_battle == 0 || s_leaving || !s_countdown.LeaveNow()) return false;
	s_roomReturn = true;
	sfxt::Log("training: back to the room (F10)");
	return true;
}

bool TakeTrainingRoomReturn()
{
	return s_roomReturn.exchange(false);
}

bool TakeTrainingSelectRequest()
{
	return s_selectRequested.exchange(false);
}

void StartTrainingFromSelect(int dummyAction)
{
	Launch("Training select's Start", "home.training_unavailable", dummyAction);
}

} // namespace sfxte
