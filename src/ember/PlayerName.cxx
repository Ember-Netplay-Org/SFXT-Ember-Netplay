// The name this copy plays under (PlayerName.hxx), and the export xlive.dll reads it through.
#include "ember/PlayerName.hxx"

#include "xlive/include/SidecarPlayerName.hxx"

#include "netplay/SettingsStore.hxx"

#include <nlohmann/json.hpp>

#include <windows.h>

#include <cstring>
#include <mutex>
#include <type_traits>

namespace sfxte {

namespace {

// A test copy's own name (SFXT_NAME), or empty.
std::string TestName()
{
	char test[64] = {};
	const DWORD length = GetEnvironmentVariableA("SFXT_NAME", test, sizeof test);
	return length && length < sizeof test ? std::string(test) : std::string();
}

} // namespace

std::string SavedDisplayName(const sf4e::netplay::SettingsStore& store)
{
	nlohmann::json saved;
	std::string error;
	if (!store.LoadLauncher(saved, error)) return {};
	const auto name = saved.find("displayName");
	return name != saved.end() && name->is_string() ? name->get<std::string>() : std::string();
}

bool TestCopy()
{
	return !TestName().empty();
}

const std::string& PlayerName()
{
	static std::once_flag read;
	static std::string name;
	std::call_once(read, [] {
		name = TestName();
		if (name.empty()) name = SavedDisplayName(sf4e::netplay::SettingsStore(sf4e::netplay::SettingsStore::DefaultDirectory()));
	});
	return name;
}

} // namespace sfxte

// xlive.dll's way to the name (xlive/include/SidecarPlayerName.hxx).
extern "C" __declspec(dllexport) unsigned __cdecl SfxtPlayerName(char* name, unsigned size)
{
	static_assert(std::is_same_v<decltype(&SfxtPlayerName), xlive::SidecarPlayerNameFn>);
	if (!name || !size) return 0;
	const std::string& player = sfxte::PlayerName();
	const unsigned length = static_cast<unsigned>(player.size() < size ? player.size() : size - 1);
	std::memcpy(name, player.data(), length);
	name[length] = 0;
	return length;
}
