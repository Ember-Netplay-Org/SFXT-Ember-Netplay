// The launcher's answers to the library's one-definition picture seams (ui/SelectionArt.hxx's game-defined members and the
// Ultra badge), which the library's menu reaches though the launcher's pages draw no fighter: the launcher runs before
// the game and has none of its pictures, so every picture is missing and no Ultra has a badge. The game's own answers
// are SfxtSelection.cxx, linked into the sidecar alone.
#include "ui/SelectionArt.hxx"
#include "ui/SelectionLabels.hxx"

#include <string>

namespace sf4e::ui {

namespace {
SelectionImage Missing() {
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
SelectionArt::GameSheet SelectionArt::PointDigitFiles() const { return {}; }
SelectionArt::GameSheet SelectionArt::LetterFiles() const { return {}; }
const char* UltraBadge(int) { return ""; }

} // namespace sf4e::ui
