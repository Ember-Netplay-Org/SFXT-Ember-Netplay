// The player's custom colours as Ember uses them (SfxtSaveColours.hxx).
#include "ember/SfxtSaveColours.hxx"

#include "ember/SfxtPick.hxx"
#include "ember/SfxtRoster.hxx"
#include "ember/SfxtSaveGems.hxx"
#include "game/VoiceOptions.hxx"
#include "sfxt/Sfxt.hxx"

#include <map>
#include <set>
#include <string>
#include <utility>

namespace sfxte::costumes {

namespace {

struct Records {
	std::uint32_t commits = 0; // CustomizeData::CommitsSeen when these were read
	std::map<std::string, sfxt::game::SaveRead> byCode;
	// The fighters and slots whose colours were said to go as their own since `commits`: said once, though the runtime
	// asks for the payload every frame a Rematch waits.
	std::set<std::pair<std::string, int>> toldOwn;
	std::optional<std::array<sfxt::game::PaletteColour, sfxt::game::kPaletteEntries>> palette;
};
Records s_records;

} // namespace

const sfxt::game::SaveRead& SavedRecord(const char* code)
{
	Records& r = s_records;
	if (r.commits != sfxt::game::CommitsSeen()) {
		r.byCode.clear();
		r.toldOwn.clear();
		r.commits = sfxt::game::CommitsSeen();
	}
	sfxt::game::SaveRead& record = r.byCode[code];
	if (!record.palettes) record = sfxt::game::SavedPalettes(code); // a failed read (the save not loaded yet) is tried again
	return record;
}

sf4e::selection::SeatPayload PayloadFor(const sf4e::selection::Pick& pick)
{
	picks::SeatTeam seat{picks::FromPick(pick), {}};
	seat.units = savegems::UnitsOf(seat.team);
	const picks::SfxtFighter* members[2] = {&seat.team.point, &seat.team.partner};
	for (std::size_t i = 0; i < 2; ++i) {
		const picks::SfxtFighter& fighter = *members[i];
		const std::optional<int> slot = looks::CustomSlotOf(fighter.colour);
		const roster::Fighter* entry = roster::FighterAt(fighter.id);
		if (entry) seat.voices[i] = sfxt::game::SavedVoice(fighter.id).value_or(sfxt::game::Voice::Default);
		if (!slot || !entry || fighter.costume < 0 || fighter.costume >= sfxt::game::kSaveCostumes) continue;
		const sfxt::game::SaveRead& saved = SavedRecord(entry->code);
		if (saved.palettes) {
			seat.palettes[i] = (*saved.palettes)[static_cast<std::size_t>(fighter.costume)][static_cast<std::size_t>(*slot)];
		} else if (s_records.toldOwn.emplace(entry->code, *slot).second) {
			sfxt::Log("costumes: %s's custom colour %d goes as its own colours: %s", entry->code, *slot + 1, sfxt::game::Describe(saved.error));
		}
	}
	return picks::ToPayload(seat);
}

std::optional<std::array<Chip, looks::kClusters>> SlotChips(int fighter, int costume, int slot)
{
	const roster::Fighter* entry = roster::FighterAt(fighter);
	if (!entry || costume < 0 || costume >= sfxt::game::kSaveCostumes || slot < 0 || slot >= sfxt::game::kSaveSlots) return std::nullopt;
	const sfxt::game::SaveRead& saved = SavedRecord(entry->code);
	if (!s_records.palette) s_records.palette = sfxt::game::GamePalette();
	if (!saved.palettes || !s_records.palette) return std::nullopt;
	std::array<Chip, looks::kClusters> chips{};
	const sfxt::game::Palette& ids = (*saved.palettes)[static_cast<std::size_t>(costume)][static_cast<std::size_t>(slot)];
	for (std::size_t cluster = 0; cluster < looks::kClusters; ++cluster) {
		const int id = ids[cluster];
		if (const std::optional<std::size_t> at = sfxt::game::PaletteEntryOf(id)) {
			const sfxt::game::PaletteColour& colour = (*s_records.palette)[*at];
			chips[cluster] = {colour.r, colour.g, colour.b, Chip::Kind::Palette};
		} else {
			chips[cluster].kind = id == 0 ? Chip::Kind::OwnFirst : Chip::Kind::OwnSecond;
		}
	}
	return chips;
}

} // namespace sfxte::costumes
