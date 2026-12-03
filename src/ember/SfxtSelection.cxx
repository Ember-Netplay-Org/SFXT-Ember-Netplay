// SFxT's pick labels (the library's ui/SelectionLabels.hxx) and pictures (ui/SelectionArt.hxx), defined once for the
// runtime, as each game defines them. The pick is a team (SfxtPick.hxx): the shared fields name the point fighter, and
// the Ultra number is the partner, so every "Ultra" a shared screen shows is the partner by name (the English catalog
// overlay calls the row Partner, SfxtLocale.inc). Costumes and colours are numbered as the game's select screen numbers
// them, from 1.
//
// No picture of the game's is read yet (fighters, stages): every one is missing, which the shared screens draw as their
// "?" card and plain names, the same at every size. Ember's own pictures (input prompts, flags) load as in every game.
#include "ember/SfxtCatalog.hxx"
#include "ember/SfxtRoster.hxx"

#include "common/GameCatalog.hxx"
#include "common/Localization.hxx"
#include "ui/SelectionArt.hxx"
#include "ui/SelectionLabels.hxx"

#include <string>

namespace sf4e::ui {

std::string StageLabel(int stageId, const selection::InstalledContent*)
{
	const std::string name = sfxte::catalog::StageName(stageId);
	return name.empty() ? std::to_string(stageId) : name;
}

std::string CostumeLabel(const selection::Pick& pick, const selection::InstalledContent*)
{
	return std::string(loc::T("selection.costume")) + " " + std::to_string(pick.costume + 1);
}

std::string ShortCostumeLabel(const selection::Pick& pick, const selection::InstalledContent* installed)
{
	return CostumeLabel(pick, installed);
}

std::string ShortAppearanceLabel(const selection::Pick& pick, const selection::InstalledContent* installed)
{
	return loc::Tf("home.selection_appearance", CostumeLabel(pick, installed), std::to_string(pick.color + 1));
}

// The partner, by name.
const char* UltraLabel(int ultra)
{
	return ember::FighterNameOr(ultra, "?");
}

const char* ShortUltraLabel(int ultra)
{
	const sfxte::roster::Fighter* partner = sfxte::roster::FighterAt(ultra);
	return partner ? partner->code : "?";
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

SelectionImage SelectionArt::Portrait(int, bool) { return Missing(); }
SelectionImage SelectionArt::Character(int, int, int, bool) { return Missing(); }
SelectionImage SelectionArt::Appearance(int, int, int) { return Missing(); }
SelectionImage SelectionArt::Ultra(int, int) { return Missing(); }
SelectionImage SelectionArt::UltraIcon(int) { return Missing(); }
SelectionImage SelectionArt::Stage(int) { return Missing(); }
SelectionImage SelectionArt::RankingEmblem(const std::string&) { return Missing(); }
// No digits or lettering of the game's: points in Ember's font.
SelectionArt::GameSheet SelectionArt::PointDigitFiles() const { return {}; }
SelectionArt::GameSheet SelectionArt::LetterFiles() const { return {}; }

} // namespace sf4e::ui
