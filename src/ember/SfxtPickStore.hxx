#pragma once

// The player's pick, kept across sessions: the team (SfxtPick.hxx), whether its point is Random, the stage choice this
// player readies with, and the look (costume and colour) last worn by each fighter, which choosing that fighter brings
// back, as SF4 and SFV Ember remember theirs. Beside it, Training's dummy (docs/design/EMBER_TRAINING.md): a team of its
// own with looks of its own, never Random, no stage of its own (Training plays on the player's stage); until it is first
// chosen, the player's team. All in sfxt-pick.json beside Ember's settings
// (SettingsStore::DefaultDirectory). The file names fighters and stages by the game's codes, so a roster read from other
// game data keeps every pick it can; what it cannot keep is fitted (picks::Fitted, the first Versus stage). Read at the
// first use, written at each change. Game thread (the overlay draws there too: the game's render thread is off).

#include "ember/SfxtPick.hxx"

#include <cstdint>
#include <map>
#include <optional>
#include <string>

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

// Whose pick: the player's (rooms, Training's fighter) or Training's dummy.
enum class Whose { Player, Dummy };

// The pick, always valid. The dummy's is never Random and has the player's stage.
const PlayerPick& CurrentPick(Whose whose = Whose::Player);
// Stores the pick, fitted to the rules, and both fighters' looks; writes the file when that changed anything. Returns
// the pick stored.
const PlayerPick& SetPick(const PlayerPick& pick, Whose whose = Whose::Player);
// Every remembered look.
const Looks& RememberedLooks(Whose whose = Whose::Player);
// `fighter` in the look `looks` remembers for them, or in their first costume and colour.
picks::SfxtFighter LookIn(const Looks& looks, int fighter);

// The file's text, and what a text holds (fitted; the default pick for text that is not one). The store's own format,
// for its tests.
struct StoredPicks {
	PlayerPick pick;
	Looks looks;
	std::optional<picks::SfxtTeam> dummy; // none until first chosen: the player's team stands in
	Looks dummyLooks;
};
std::string PickJson(const StoredPicks& stored);
StoredPicks PickFromJson(const std::string& text);

} // namespace sfxte
