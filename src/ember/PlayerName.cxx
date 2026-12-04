// The name this copy plays under (PlayerName.hxx).
#include "ember/PlayerName.hxx"

#include "ember/SfxtSettings.hxx"

#include "netplay/SettingsStore.hxx"
#include "sfxt/Sfxt.hxx"

#include <nlohmann/json.hpp>

#include <cstdio>
#include <cstring>
#include <mutex>
#include <optional>
#include <random>
#include <utility>

namespace sfxte {

namespace {

std::string s_testName; // set once, in DllMain, before any thread asks

} // namespace

void UseTestName(std::string name)
{
	s_testName = std::move(name);
}

namespace {

std::string DisplayName(const nlohmann::json& launcher)
{
	const auto name = launcher.find("displayName");
	return name != launcher.end() && name->is_string() ? name->get<std::string>() : std::string();
}

} // namespace

std::string SavedDisplayName(const sf4e::netplay::SettingsStore& store)
{
	std::string error;
	const std::optional<nlohmann::json> saved = settings::ReadSaved(store, settings::View::Launcher, error);
	return saved ? DisplayName(*saved) : std::string();
}

std::string FreshPlayerName(std::uint32_t random)
{
	char name[16];
	std::snprintf(name, sizeof name, "Player-%04u", static_cast<unsigned>(random % 10000));
	return name;
}

std::string SettledName(const sf4e::netplay::SettingsStore& store, const SaveLauncher& save)
{
	std::string error;
	const std::optional<nlohmann::json> saved = settings::ReadSaved(store, settings::View::Launcher, error);
	if (saved)
		if (std::string name = DisplayName(*saved); !name.empty()) return name;
	const std::string fresh = FreshPlayerName(std::random_device{}());
	if (saved) {
		if (save({{"displayName", fresh}}, error))
			sfxt::Log("ember: a first start: the player's name is %s (saved; renamed in Settings)", fresh.c_str());
		else
			sfxt::Log("ember: a first start: the player's name %s could not be saved (%s): a new one at the next start",
				fresh.c_str(), error.c_str());
	} else {
		sfxt::Log("ember: Ember's settings could not be read (%s): the player plays as %s for this start", error.c_str(),
			fresh.c_str());
	}
	return fresh;
}

bool TestCopy()
{
	return !s_testName.empty();
}

const std::string& PlayerName()
{
	static std::once_flag read;
	static std::string name;
	std::call_once(read, [] {
		name = s_testName;
		if (name.empty()) {
			const sf4e::netplay::SettingsStore store = settings::Store();
			name = SettledName(store, [&store](const nlohmann::json& snapshot, std::string& error) {
				return settings::SaveLauncherNow(store, snapshot, error);
			});
		}
	});
	return name;
}

unsigned CopyPlayerName(char* name, unsigned size)
{
	if (!name || !size) return 0;
	const std::string& player = PlayerName();
	const unsigned length = static_cast<unsigned>(player.size() < size ? player.size() : size - 1);
	std::memcpy(name, player.data(), length);
	name[length] = 0;
	return length;
}

} // namespace sfxte
