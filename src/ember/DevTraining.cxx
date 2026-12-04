// A developer's switches for Training (DevTraining.hxx).
#include "ember/DevTraining.hxx"

#include "ember/SfxtTraining.hxx"
#include "ember/SfxtTrainingLab.hxx"
#include "game/TrainingMode.hxx"
#include "sfxt/Sfxt.hxx"

#include "netplay/SettingsStore.hxx"
#include "sf4e/sf4e__NetplayFacade.hxx"
#include "training/RecordingFile.hxx"
#include "ui/TrainingPanel.hxx"

#include <windows.h>

#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace sfxte {

namespace {

namespace facade = sf4e::NetplayFacade;
namespace commands = sf4e::commands;
using Snapshot = facade::RuntimeSnapshot;
using sf4e::netplay::RoomState;

// SFXT_DEV_TRAINING=home[,<seconds>] or select: Home's Training row (the runtime's command, which opens Training select), then
// Training select's Start three seconds later; with seconds, Ember leaves the battle (as the call does) that long after
// it runs. Once per process, out of a room.
void TickDevTraining() {
	static const char* setting = std::getenv("SFXT_DEV_TRAINING");
	// "select": Home's Training row alone (Training select stays open, for its pages to be looked at).
	static const bool selectOnly = setting && std::strcmp(setting, "select") == 0;
	static const bool home = setting && (std::strncmp(setting, "home", 4) == 0 || selectOnly);
	static const int leaveSeconds = home && setting[4] == ',' ? std::atoi(setting + 5) : 0;
	enum class Step { Ask, Start, Leave, Done };
	static Step step = Step::Ask;
	static ULONGLONG at = 0;
	if (!home || step == Step::Done) return;
	const std::shared_ptr<const Snapshot> snapshot = facade::GetRuntimeSnapshotShared();
	const ULONGLONG now = GetTickCount64();
	switch (step) {
	case Step::Ask:
		if (!snapshot || !snapshot->atMainMenu || snapshot->session.room != RoomState::Idle) return;
		facade::SubmitRuntimeCommand(commands::Training{snapshot->session.generation, sf4e::TrainingEntry::Home});
		sfxt::Log("dev training: Home's Training row");
		step = selectOnly ? Step::Done : Step::Start;
		at = now + 3000;
		return;
	case Step::Start:
		if (now < at) return;
		sfxt::Log("dev training: Training select's Start");
		StartTrainingFromSelect();
		step = leaveSeconds ? Step::Leave : Step::Done;
		at = 0;
		return;
	case Step::Leave:
		if (!ReadTrainingView().available) return;
		if (!at) at = now + static_cast<ULONGLONG>(leaveSeconds) * 1000;
		if (now < at) return;
		sfxt::Log("dev training: leaving the battle %d s after it ran: %s", leaveSeconds, sfxt::game::LeaveTraining() ? "asked" : "not taken");
		step = Step::Done;
		return;
	case Step::Done: return;
	}
}

// SFXT_DEV_TRAINING_DUMMY=<stand|crouch|jump|cpu|record|playback>: every Training launch's dummy starts that way (a
// Training setting, as a player would leave it in the pause menu). Once per process.
void ReadDevTrainingDummy() {
	static bool read = false;
	if (std::exchange(read, true)) return;
	const char* name = std::getenv("SFXT_DEV_TRAINING_DUMMY");
	if (!name || !*name) return;
	if (const std::optional<sfxt::game::DummyAction> action = sfxt::game::DummyActionNamed(name)) SetTrainingDummy(action);
	else sfxt::Log("dev training: SFXT_DEV_TRAINING_DUMMY=%s is not stand|crouch|jump|cpu|record|playback: the game's own", name);
}

// The named recording of the lab's recordings folder loaded into the selected slot to play as Player 1, the
// recordings page's Load with the other side (the page always loads for the dummy).
bool LoadRecordingForPlayer(const sf4e::training::View& view, const std::string& name) {
	std::ifstream file(std::filesystem::path(sf4e::netplay::SettingsStore::DefaultDirectory()) / "recordings" / (name + ".json"), std::ios::binary);
	std::stringstream text;
	text << file.rdbuf();
	sf4e::training::Command load;
	load.action = sf4e::training::Action::Load;
	load.generation = view.generation;
	load.side = 0;
	std::string error;
	return file && sf4e::training::ImportRecording(text.str(), load.frames, error) && SubmitTrainingLab(load);
}

// SFXT_DEV_LAB=<recording>[,<seconds>][,p1]: in each Training battle, that long after it runs (5 s), Ember's lab loads the
// named recording (the lab's recordings folder) into its selected slot and plays it, looping, on the dummy (with p1: as
// Player 1, the dummy left to the game), as the lab's Load and Play would. Its frames show in the log (training lab,
// frame meter).
void TickDevLab() {
	static const char* setting = std::getenv("SFXT_DEV_LAB");
	if (!setting || !*setting) return;
	static const std::string name(setting, std::strcspn(setting, ","));
	static const int seconds = std::strchr(setting, ',') ? std::atoi(std::strchr(setting, ',') + 1) : 5;
	static const bool player = std::strstr(setting, ",p1") != nullptr;
	static std::uint64_t done = 0, seen = 0;
	static ULONGLONG since = 0;
	const sf4e::training::View view = ReadTrainingLab();
	if (!view.available || !view.ready || view.generation == done) return;
	const ULONGLONG now = GetTickCount64();
	if (view.generation != seen) {
		seen = view.generation;
		since = now;
	}
	if (now - since < static_cast<ULONGLONG>(seconds) * 1000) return;
	done = view.generation;
	const auto submit = [](sf4e::training::Command command) { return SubmitTrainingLab(command); };
	const bool loaded = player ? LoadRecordingForPlayer(view, name) : sf4e::ui::LoadTrainingRecording(view, submit, name);
	if (loaded) sf4e::ui::TrainingPlayPress(view, submit);
	sfxt::Log("dev lab: recording %s %s%s", name.c_str(), loaded ? "loaded and played" : "not loaded", player ? " as Player 1" : "");
}

// SFXT_DEV_HITBOXES=1: the lab's hitbox viewer on (for this process; training.json is not written). Once per process.
void ReadDevHitboxes() {
	static bool read = false;
	if (std::exchange(read, true) || !std::getenv("SFXT_DEV_HITBOXES")) return;
	sf4e::training::MeterOptions options = sf4e::ui::TrainingMeterOptions();
	options.hitboxes = true;
	sf4e::ui::SetTrainingMeterOptions(options);
	sfxt::Log("dev training: the hitbox viewer is on");
}

} // namespace

void TickDevTrainingSwitches() {
	ReadDevTrainingDummy();
	ReadDevHitboxes();
	TickDevLab();
	TickDevTraining();
}

} // namespace sfxte
