// The name this copy plays under (PlayerName.hxx).
#include "ember/PlayerName.hxx"

#include "ember/SfxtSettings.hxx"

#include "netplay/SettingsStore.hxx"

#include <nlohmann/json.hpp>

#include <cstring>
#include <mutex>
#include <optional>
#include <utility>

namespace sfxte {

namespace {

std::string s_testName; // set once, in DllMain, before any thread asks

} // namespace

void UseTestName(std::string name)
{
	s_testName = std::move(name);
}

std::string SavedDisplayName(const sf4e::netplay::SettingsStore& store)
{
	std::string error;
	const std::optional<nlohmann::json> saved = settings::ReadSaved(store, settings::View::Launcher, error);
	if (!saved) return {};
	const auto name = saved->find("displayName");
	return name != saved->end() && name->is_string() ? name->get<std::string>() : std::string();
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
		if (name.empty()) name = SavedDisplayName(sf4e::netplay::SettingsStore(sf4e::netplay::SettingsStore::DefaultDirectory()));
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
