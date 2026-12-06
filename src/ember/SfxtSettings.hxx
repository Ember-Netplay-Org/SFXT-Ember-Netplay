#pragma once

// Ember's settings for this copy (the library's SettingsStore, beside the sidecar: ProductIdentity::settingsBesideModule,
// so each copy on one PC keeps its own), written by one SettingsWriter for the process: the player's preferences (the
// launcher section, SfxtGame's Preferences) and the picker's pick (the overlay section, SfxtPickStore), as SF4 and SFV
// Ember keep theirs. A write is a snapshot queued from the game thread and written by the writer's own thread; a newer
// snapshot replaces one still pending, so a pick stepped through quickly is one write.

#include <cstdint>
#include <optional>
#include <string>

#include <nlohmann/json.hpp>

namespace sf4e::netplay {
class SettingsStore;
}

namespace sfxte::settings {

// The settings to read (each read is a file read: once, at a first use).
sf4e::netplay::SettingsStore Store();

// One view of `store`'s settings, read now on the calling thread: the launcher view (the preferences, the name) or the
// overlay (the picker's pick). The lock another copy or this copy's writer holds for a moment (ReadFailure::Busy) is
// waited out, kBusyTries tries kBusyWaitMs apart; anything else, or a lock held past them, is none, `error` saying why.
enum class View { Launcher, Overlay };
constexpr int kBusyTries = 10;
constexpr unsigned kBusyWaitMs = 20;
std::optional<nlohmann::json> ReadSaved(const sf4e::netplay::SettingsStore& store, View view, std::string& error);

// A launcher-section snapshot written now, on the calling thread, merged into what `store` holds (the store's own lock
// covers the read, merge and replace), its lock waited out as ReadSaved waits it. For the one write that comes before
// the writer has anything to do and must not start its thread: the player's first name (PlayerName.hxx).
bool SaveLauncherNow(const sf4e::netplay::SettingsStore& store, const nlohmann::json& snapshot, std::string& error);

// A launcher-section or overlay-section snapshot queued for writing; its revision, 0 when it was refused (the writer
// stopped at the game's exit, or the snapshot is not an object).
std::uint64_t QueueLauncher(nlohmann::json snapshot);
std::uint64_t QueueOverlay(nlohmann::json snapshot);

// The launcher section's write has reached `revision`; a write is pending; the last write's error (empty: none).
bool LauncherSaved(std::uint64_t revision);
bool Pending();
std::string Error();

// The player's controller layer setting (settings.json's controllerLayer: on unless turned off), read now on the calling
// thread: the controller layer's thread asks it once, at its start (the library's common/XInputLayerThread). Unreadable
// settings are taken as on.
bool SavedControllerLayer();

// The game exits (EmberHost): what is queued is written, nothing is taken after. Logs when something could not be.
void Stop();

} // namespace sfxte::settings
