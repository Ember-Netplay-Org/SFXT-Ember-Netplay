// Ember's settings for this copy and their one writer (SfxtSettings.hxx).
#include "ember/SfxtSettings.hxx"

#include "sfxt/Sfxt.hxx"

#include "netplay/SettingsStore.hxx"
#include "netplay/SettingsWriter.hxx"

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

void Stop()
{
	s_stopped = true;
	if (!s_writer) return;
	s_writer->Stop();
	if (s_writer->GetStatus().pending) sfxt::Log("ember: the settings could not be saved before exit: %s", Error().c_str());
}

} // namespace sfxte::settings
