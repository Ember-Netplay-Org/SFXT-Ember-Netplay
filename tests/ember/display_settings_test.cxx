// The player's Borderless setting as the display window reads it (src/ember/SfxtDisplayWindow.hxx BorderlessFrom): the
// value written into this copy's settings (the launcher's snapshot, netplay/SettingsStore), read back through the
// library's one preferences reader. The setting is PlayerPreferences::borderless, off by default.

#include "ember/SfxtDisplayWindow.hxx"

#include <doctest/doctest.h>

#include "netplay/SettingsStore.hxx"

#include <filesystem>

using sf4e::netplay::SettingsStore;

namespace {

// A settings folder of its own under the temporary folder, emptied first.
std::filesystem::path FreshSettingsFolder(const char* name)
{
	const std::filesystem::path folder = std::filesystem::temp_directory_path() / name;
	std::error_code error;
	std::filesystem::remove_all(folder, error);
	std::filesystem::create_directories(folder, error);
	return folder;
}

// What the launcher saved in a fresh settings folder reads back as, through the store and the preferences' reader.
bool ReadBorderless(const char* name, const nlohmann::json& saved)
{
	const SettingsStore store(FreshSettingsFolder(name).wstring());
	std::string error;
	REQUIRE(store.SaveLauncher(saved, error));
	nlohmann::json loaded;
	REQUIRE(store.LoadLauncher(loaded, error));
	return sfxte::display::BorderlessFrom(loaded);
}

} // namespace

TEST_CASE("the Borderless setting is off until the player turns it on, and its store round trip keeps each value")
{
	CHECK(!ReadBorderless("sfxt-display-borderless-unset", nlohmann::json::object()));
	CHECK(ReadBorderless("sfxt-display-borderless-on", {{"borderless", true}}));
	CHECK(!ReadBorderless("sfxt-display-borderless-off", {{"borderless", false}}));
	// The launcher's file holds the whole profile; the one setting is read out of it beside the others.
	CHECK(ReadBorderless("sfxt-display-borderless-beside", {{"displayName", "player1"}, {"borderless", true}, {"inputDelay", 2}}));
	CHECK(!ReadBorderless("sfxt-display-borderless-typed", {{"borderless", 1}})); // not a bool: the default stays
}
