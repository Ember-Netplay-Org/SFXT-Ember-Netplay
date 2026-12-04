#pragma once

// The player's pick, kept across sessions: the team (SfxtPick.hxx), whether its point is Random, the stage choice this
// player readies with, and the look (costume and colour) last worn by each fighter, which choosing that fighter brings
// back, as SF4 and SFV Ember remember theirs. Beside it, Training's dummy (docs/design/EMBER_TRAINING.md): a team of its
// own with looks of its own, never Random, no stage of its own (Training plays on the player's stage); until it is first
// chosen, the player's team. All in the overlay section of Ember's settings ("sfxtPicks", SfxtSettings), as SF4's and
// SFV's picks are: read once at the first use, and each change queued to the settings' writer, which writes it off the
// game thread (a pick stepped through quickly is one write). It names fighters and stages by the game's codes, so a
// roster read from other game data keeps every pick it can; what it cannot keep is fitted (picks::Fitted, the first
// Versus stage). A settings file that could not be read is never written over by this run's picks.
//
// In a lab build, a test rig's pick file (sfxt-pick.json beside the settings, written before the game starts: the rigs'
// write-pick.py) is taken at the first use, in place of the saved pick, and removed (UseRigPickFile). Game thread (the
// overlay draws there too: the game's render thread is off).

#include "ember/SfxtPick.hxx"

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>

#include <nlohmann/json.hpp>

namespace sfxte {

struct PlayerPick {
	picks::SfxtTeam team;
	std::int64_t stage = 0; // a Versus stage choice (roster::StageChoice), or catalog::kRandomStage
	// The point is Random: the runtime rolls it for each game (room::RandomFighterPick), and team.point is the last roll.
	bool random = false;
};

bool operator==(const PlayerPick& a, const PlayerPick& b);

// The costume and colour last worn by each fighter that has been on a team, by fighter id.
using Looks = std::map<int, picks::SfxtFighter>;

// A lab build's (EmberHost, from the sidecar's layer, in DllMain): the first use takes `file` when it is there.
void UseRigPickFile(std::filesystem::path file);

// Whose pick: the player's (rooms, Training's fighter) or Training's dummy. Every read and write names it.
enum class Whose { Player, Dummy };
// What a pick may hold: the player's may be Random and has a stage of its own (where the room lets them choose it); the
// dummy's is never Random and has no stage (Training plays on the player's). The store keeps the dummy's so (its team
// alone is stored), and the pick screens offer no more (SfxtPickPages).
struct PickRules {
	bool random;
	bool stage;
};
constexpr PickRules RulesOf(Whose whose) {
	return whose == Whose::Player ? PickRules{true, true} : PickRules{false, false};
}

// The pick, always valid. The dummy's is never Random and has the player's stage.
const PlayerPick& CurrentPick(Whose whose);
// Stores the pick, fitted to the rules, and both fighters' looks; queues them for the settings when that changed
// anything. Returns the pick stored.
const PlayerPick& SetPick(const PlayerPick& pick, Whose whose);
// Every remembered look.
const Looks& RememberedLooks(Whose whose);
// `fighter` in the look `looks` remembers for them, or in their first costume and colour.
picks::SfxtFighter LookIn(const Looks& looks, int fighter);

// The pick as the settings hold it, and what a value holds (fitted; the default pick for a value that is not one). The
// store's own format, for its tests.
struct StoredPicks {
	PlayerPick pick;
	Looks looks;
	std::optional<picks::SfxtTeam> dummy; // none until first chosen: the player's team stands in
	Looks dummyLooks;
	bool operator==(const StoredPicks&) const = default;
};
nlohmann::json PickJson(const StoredPicks& stored);
StoredPicks PickFromJson(const nlohmann::json& value);

} // namespace sfxte
