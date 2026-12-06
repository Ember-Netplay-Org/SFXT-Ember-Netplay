// The gem rule of the room this player is in, and the copy from the game's save (SfxtSaveGems.hxx): the parts of the gem
// choices that read the live session and the loaded save. Game thread.
#include "ember/SfxtSaveGems.hxx"

#include "ember/SfxtPickStore.hxx"
#include "ember/SfxtRoster.hxx"
#include "game/GemUnits.hxx"
#include "sfxt/Sfxt.hxx"

#include "sf4e/sf4e__RuntimeSession.hxx"

#include <windows.h>

#include <algorithm>
#include <string>

namespace sfxte::savegems {

namespace {

std::string Utf8(const std::u16string& text)
{
	if (text.empty()) return {};
	const auto* wide = reinterpret_cast<const wchar_t*>(text.data());
	const int size = WideCharToMultiByte(CP_UTF8, 0, wide, static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
	std::string out(static_cast<std::size_t>(size > 0 ? size : 0), ' ');
	if (size > 0) WideCharToMultiByte(CP_UTF8, 0, wide, static_cast<int>(text.size()), out.data(), size, nullptr, nullptr);
	return out;
}

// A unit the save holds, as one of Ember's sets: packed, and only one the game's rules allow.
std::optional<GemSet> SetFromSave(const sfxt::game::SavedGemUnit& saved)
{
	gems::Unit unit = gems::kEmptyUnit;
	std::copy(saved.gems.begin(), saved.gems.end(), unit.begin());
	unit = gems::Packed(unit);
	if (unit == gems::kEmptyUnit || gems::Check(unit) != gems::UnitProblem::None) return std::nullopt;
	return GemSet{Utf8(saved.name), unit};
}

} // namespace

gems::Rule TableRule()
{
	const auto& netplay = ember::RuntimeSession::netplay;
	if (!netplay) return gems::Rule::Casual;
	const auto& lobby = netplay->client._lobbyData;
	const bool seated = !lobby.id.host.empty() || !lobby.id.key.empty();
	return seated && gems::ValidRule(lobby.gameRule) ? static_cast<gems::Rule>(lobby.gameRule) : gems::Rule::Casual;
}

picks::SfxtTeam RoomTeam(const picks::SfxtTeam& team)
{
	return FittedToRule(team, TableRule());
}

Copied CopyFromGameSave()
{
	Copied copied;
	for (int fighter = 0; fighter < roster::FighterCount(); ++fighter) {
		const sfxt::game::GemUnitsRead read = sfxt::game::SavedGemUnitsOf(roster::FighterAt(fighter)->code);
		if (!read.units) {
			// A fighter the save has no record for (the console guests on a save from before them) is not a failure.
			if (read.error != sfxt::game::GemReadError::NoFighter)
				sfxt::Log("gems: %s's saved units could not be read: %s", roster::FighterAt(fighter)->code, sfxt::game::Describe(read.error));
			continue;
		}
		copied.saveRead = true;
		for (int set = 0; set < gems::kOwnSets; ++set) {
			const std::optional<GemSet> fromSave = SetFromSave((*read.units)[static_cast<std::size_t>(set)]);
			const GemSet& mine = GemSetsOf(fighter)[static_cast<std::size_t>(set)];
			if (!fromSave || mine.unit != gems::kEmptyUnit || !mine.name.empty()) continue;
			copied.sets += SetGemSet(fighter, set, *fromSave) ? 1 : 0;
		}
	}
	sfxt::Log("gems: %d sets copied from the game's save%s", copied.sets, copied.saveRead ? "" : " (it could not be read)");
	return copied;
}

} // namespace sfxte::savegems
