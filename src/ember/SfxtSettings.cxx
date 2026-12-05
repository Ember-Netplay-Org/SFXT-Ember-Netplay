// Ember's settings for this copy and their one writer (SfxtSettings.hxx).
#include "ember/SfxtSettings.hxx"

#include "sfxt/Sfxt.hxx"

#include "netplay/BoolPreferenceJson.hxx"
#include "netplay/PlayerPreferences.hxx"
#include "netplay/SettingsStore.hxx"
#include "netplay/SettingsWriter.hxx"

#include <windows.h>

#include <exception>
#include <memory>

namespace sfxte::settings {

namespace {

std::unique_ptr<sf4e::netplay::SettingsWriter> s_writer;
bool s_stopped = false;

sf4e::netplay::SettingsWriter* Writer()
{
	if (s_stopped) return nullptr;
	if (!s_writer) s_writer = std::make_unique<sf4e::netplay::SettingsWriter>(sf4e::netplay::SettingsStore::DefaultDirectory());
	return s_writer.get();
}

} // namespace

sf4e::netplay::SettingsStore Store()
{
	return sf4e::netplay::SettingsStore(sf4e::netplay::SettingsStore::DefaultDirectory());
}

std::optional<nlohmann::json> ReadSaved(const sf4e::netplay::SettingsStore& store, View view, std::string& error)
{
	for (int tries = 1;; ++tries) {
		nlohmann::json value;
		sf4e::netplay::ReadFailure why = sf4e::netplay::ReadFailure::None;
		const bool read = view == View::Launcher ? store.LoadLauncher(value, error, &why) : store.LoadOverlay(value, error, &why);
		if (read) return value;
		if (why != sf4e::netplay::ReadFailure::Busy || tries == kBusyTries) return std::nullopt;
		Sleep(kBusyWaitMs);
	}
}

bool SaveLauncherNow(const sf4e::netplay::SettingsStore& store, const nlohmann::json& snapshot, std::string& error)
{
	for (int tries = 1;; ++tries) {
		sf4e::netplay::ReadFailure why = sf4e::netplay::ReadFailure::None;
		if (store.SaveLauncher(snapshot, error, &why)) return true;
		if (why != sf4e::netplay::ReadFailure::Busy || tries == kBusyTries) return false;
		Sleep(kBusyWaitMs);
	}
}

std::uint64_t QueueLauncher(nlohmann::json snapshot)
{
	sf4e::netplay::SettingsWriter* writer = Writer();
	return writer ? writer->QueueLauncher(std::move(snapshot)) : 0;
}

std::uint64_t QueueOverlay(nlohmann::json snapshot)
{
	sf4e::netplay::SettingsWriter* writer = Writer();
	return writer ? writer->QueueOverlay(std::move(snapshot)) : 0;
}

bool LauncherSaved(std::uint64_t revision)
{
	return s_writer && revision && s_writer->SavedLauncherRevision() >= revision;
}

bool Pending()
{
	return s_writer && s_writer->GetStatus().pending;
}

std::string Error()
{
	return s_writer ? s_writer->GetStatus().error : std::string();
}

bool SavedControllerLayer()
{
	const bool fallback = sf4e::netplay::PlayerPreferences{}.controllerLayer;
	std::string error;
	const std::optional<nlohmann::json> saved = ReadSaved(Store(), View::Launcher, error);
	if (!saved) {
		sfxt::Log("pads: Ember's settings could not be read (%s); the controller layer is taken as %s", error.c_str(), fallback ? "on" : "off");
		return fallback;
	}
	sf4e::netplay::PlayerPreferences preferences;
	try {
		sf4e::netplay::ReadBoolPreferences(*saved, preferences);
	} catch (const std::exception&) {
		sfxt::Log("pads: the saved settings hold a value that is not on or off; the controller layer is taken as %s", fallback ? "on" : "off");
		return fallback;
	}
	return preferences.controllerLayer;
}

void Stop()
{
	s_stopped = true;
	if (!s_writer) return;
	s_writer->Stop();
	if (s_writer->GetStatus().pending) sfxt::Log("ember: the settings could not be saved before exit: %s", Error().c_str());
}

} // namespace sfxte::settings
