// SFxT's pick labels (the library's ui/SelectionLabels.hxx) and pictures (ui/SelectionArt.hxx), defined once for the
// runtime, as each game defines them. The pick is a team (SfxtPick.hxx): the shared fields name the point fighter, and
// the Ultra number is the partner, so every "Ultra" a shared screen shows is the partner by name (the English catalog
// overlay calls the row Partner, SfxtLocale.inc). Costumes are named as the game names them; a look's label names the
// costume alone (EMBER_COSTUMES.md: the opponent sees the costume, never the colours, outside the battle).
//
// The game's pictures are the picker's (SfxtPictures): a fighter is their face from the game's select screen, for the
// portrait and the figure alike (the game has no picture of a whole fighter, nor of a costume or a colour), the partner
// is theirs, a stage its picture's card, and a rank the game's Battle Class emblem. Ember's own pictures (input prompts,
// flags) load as in every game.
#include "ember/SfxtCatalog.hxx"
#include "ember/SfxtOverlay.hxx"
#include "ember/SfxtPictures.hxx"
#include "ember/SfxtRanks.hxx"
#include "ember/SfxtRoster.hxx"

#include "common/GameCatalog.hxx"
#include "common/Localization.hxx"
#include "ui/SelectionArt.hxx"
#include "ui/SelectionLabels.hxx"

#include <string>

namespace sf4e::ui {

std::string StageLabel(int stageId, const selection::InstalledContent*)
{
	if (stageId == sfxte::catalog::kRandomStage) return loc::T("selection.random");
	const std::string name = sfxte::catalog::StageName(stageId);
	return name.empty() ? std::to_string(stageId) : name;
}

// The costume by the game's name (Original, Swap, Alternate): what a seat's caption shows to everyone. Colours are never
// named to others (a custom colour is its owner's until the battle draws it).
std::string CostumeLabel(const selection::Pick& pick, const selection::InstalledContent*)
{
	return sfxte::roster::CostumeName(pick.costume);
}

std::string ShortCostumeLabel(const selection::Pick& pick, const selection::InstalledContent* installed)
{
	return CostumeLabel(pick, installed);
}

std::string ShortAppearanceLabel(const selection::Pick& pick, const selection::InstalledContent* installed)
{
	return CostumeLabel(pick, installed);
}

// The partner, by name.
const char* UltraLabel(int ultra)
{
	return ember::FighterNameOr(ultra, "?");
}

// A narrow place names the partner whole too: a code would read as a typo. (A seat names the whole team itself, "Ryu &
// Ken · Costume 1", from the catalog's lineup, SfxtCatalog.cxx ShownTeam.)
const char* ShortUltraLabel(int ultra)
{
	return UltraLabel(ultra);
}

// No badge: the partner's name says it.
const char* UltraBadge(int)
{
	return "";
}

std::string UltraName(int fighter, int ultra)
{
	return ember::ValidFighter(fighter) ? UltraLabel(ultra) : std::string();
}

std::string UltraMove(int fighter, int ultra)
{
	return UltraName(fighter, ultra);
}

namespace {
SelectionImage Missing()
{
	SelectionImage image;
	image.missing = true;
	return image;
}
} // namespace

SelectionImage SelectionArt::Portrait(int fighter, bool) { return sfxte::overlay::Pictures().Face(fighter); }
SelectionImage SelectionArt::Character(int fighter, int, int, bool) { return sfxte::overlay::Pictures().Face(fighter); }
SelectionImage SelectionArt::Appearance(int, int, int) { return Missing(); }
SelectionImage SelectionArt::Ultra(int, int ultra) { return sfxte::overlay::Pictures().Face(ultra); }
SelectionImage SelectionArt::UltraIcon(int) { return Missing(); }
SelectionImage SelectionArt::Stage(int choice)
{
	if (const auto place = sfxte::roster::VersusStageOf(choice)) return sfxte::overlay::Pictures().Stage(place->stage);
	return choice == sfxte::catalog::kRandomStage ? sfxte::overlay::Pictures().RandomStage() : Missing();
}
// A Battle Class emblem by its entry in the game's emblem archive (Branding::rankingClasses, SfxtRanks.hxx); an entry that
// is not one of the ten is none.
SelectionImage SelectionArt::RankingEmblem(const std::string& entry)
{
	const int index = sfxte::ranks::ClassOfEmblem(entry);
	return index < 0 ? Missing() : sfxte::overlay::Pictures().Emblem(index);
}
// No digits or lettering of the game's: points in Ember's font.
SelectionArt::GameSheet SelectionArt::PointDigitFiles() const { return {}; }
SelectionArt::GameSheet SelectionArt::LetterFiles() const { return {}; }

} // namespace sf4e::ui
