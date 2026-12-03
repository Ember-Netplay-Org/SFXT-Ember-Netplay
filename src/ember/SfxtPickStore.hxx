#pragma once

// The player's pick, kept across sessions: the team (SfxtPick.hxx) and the stage choice this player readies with, in
// sfxt-pick.json beside Ember's settings (SettingsStore::DefaultDirectory). The file names fighters and stages by the
// game's codes, so a roster read from other game data keeps every pick it can; what it cannot keep is fitted
// (picks::Fitted, the first Versus stage). Read at the first use, written at each change. Game thread (the overlay draws
// there too: the game's render thread is off).

#include "ember/SfxtPick.hxx"

#include <cstdint>
#include <string>

namespace sfxte {

struct PlayerPick {
	picks::SfxtTeam team;
	std::int64_t stage = 0; // a Versus stage choice (roster::StageChoice)
};

bool operator==(const PlayerPick& a, const PlayerPick& b);

// The pick, always valid.
const PlayerPick& CurrentPick();
// Stores the pick, fitted to the rules; writes the file when that changed it. Returns the pick stored.
const PlayerPick& SetPick(const PlayerPick& pick);

// The file's text for a pick, and the pick a text holds (fitted; the default pick for text that is not one). The store's
// own format, for its tests.
std::string PickJson(const PlayerPick& pick);
PlayerPick PickFromJson(const std::string& text);

} // namespace sfxte
