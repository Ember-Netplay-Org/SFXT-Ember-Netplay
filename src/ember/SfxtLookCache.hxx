#pragma once

// The costume pictures on disk (docs/design/EMBER_COSTUMES.md, "The pass" and "The framing rule"), all under
// `<settings>\looks\`, each look's files named by its key's stem (SfxtLookStamp FileName: "RYU-1" a costume's own
// colours, "RYU-1-c2-<ids>" a custom slot's, taken as the player left the editor):
//   <stem>.src.png            the source grab (preview::kSourceBox: the editor's whole model side)
//   <stem>.cut.png            in LookStyle::CutOut, the figure cut out of the same box (preview::SolveCutOut), RGBA,
//                             premultiplied (light without coverage, a glow, keeps its colour at alpha 0)
//   backdrop.png              the editor's backdrop, the per-pixel mode of the grabs (preview::Backdrop), once the pass
//                             has taken every look
//   <stem>.png                the picture the picker shows: the figure fitted by the framing rule (preview::FitFigure);
//                             a cut-out's box is its coverage (RGBA, straight alpha for the picker's blend), a walled
//                             one's is what differs from the backdrop (RGB) or, before the backdrop is known, the
//                             standing frame at the model's place. A look whose cut-out could not be made (logged)
//                             shows its walled source: the wall is the fallback, look by look
//   stamp.txt, crop.txt       the drawn game data (sfxt::ReadDrawnDataFingerprint: not the voices or the guests) and
//                             grab format (another empties the folder), and the framing rule's version (another frames
//                             every picture again from its cut-out or source as the folder opens: seconds, not a pass)
// The package brings every costume's picture and cut-out (assets\looks beside the sidecar, from a pass over the same
// game data, with its stamp.txt and crop.txt): opening the folder fills in the looks it lacks from there.
// Bounded (kFolderLimit). The functions below are the game thread's: they keep the index of what the folder holds. The
// folder is opened (stamped, swept, listed), and every PNG read, encoded and written, by the folder's writer, a thread
// of its own, so no file costs a frame however slow the disk: the game thread hands it work (at most a few jobs at
// once) and takes back what each finished job did.

#include "ember/SfxtLookStamp.hxx"
#include "preview/PreviewCapture.hxx"
#include "preview/PreviewImage.hxx"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace sfxte::costumes {

// How the pictures are made (docs/design/EMBER_COSTUMES.md 6.2): the figure cut out of the editor's frame, or before
// the editor's brick wall as the editor shows it.
constexpr sfxt::preview::LookStyle kLookStyle = sfxt::preview::LookStyle::CutOut;
// The grabs' format: the source box and size, the editor's presentation, the style. Another takes every look again (a
// cache of walled looks stays valid for LookStyle::Wall).
constexpr int GrabFormat(sfxt::preview::LookStyle style)
{
	return style == sfxt::preview::LookStyle::Wall ? 2 : 3;
}
// The folder holds at most this much; nothing more is written past it (155 sources and pictures take about 70 MB).
constexpr std::uintmax_t kFolderLimit = 128ull << 20;

// The stamp of this game's data and the grab format; none until the game data's fingerprint has been read.
std::optional<CacheStamp> GameStamp();
// The folder for `stamp`, opened by the writer: emptied and stamped again when it holds another's, files a write left
// unfinished swept, every picture framed again when another rule framed it, the package's looks filled in, the looks
// listed. The first call starts the writer and hands it the opening; each call after says whether the index is there yet.
// Unavailable, logged, when the writer's thread cannot start: then no picture is taken (none is ever encoded, and no
// file touched, on the game thread).
enum class Opening { Reading, Open, Unavailable };
Opening OpenLooks(const CacheStamp& stamp);
// A look whose picture is in the folder.
bool HasLook(const LookKey& key);
// A look's picture: its file, whether it is the figure cut out (else the walled picture, an opaque rectangle), and the
// custom slot whose colours it shows (none: the costume's own).
struct LookPicture {
	std::filesystem::path file;
	bool cutOut = false;
	std::optional<int> customSlot;
};
// The picture of `key`, once its look is taken.
std::optional<LookPicture> PictureFile(const LookKey& key);
// Grows each time a picture is written again: the picker lets its decoded ones go.
std::uint32_t PicturesRevision();
// Hands `sources` to the writer as `key`'s: its cut-out, source and picture are encoded and written there, and the look
// joins the index once they are (TakeWrittenLook); a custom slot's other picture (other ids) goes then, the slot keeps
// one. `note` rides along to the report (what the grab held). A visit hands over one look as the player leaves.
void WriteLook(const LookKey& key, sfxt::preview::LookSources sources, std::string note);
// A look the writer has finished with: written (its picture is in the folder), or why not.
struct LookWritten {
	LookKey key;
	std::string note;
	std::string failure; // empty: written
	long long writeMs = 0; // the writer's time on it
};
// The next look the writer has finished with, once each.
std::optional<LookWritten> TakeWrittenLook();
// How many looks the folder holds.
std::size_t LookCount();

} // namespace sfxte::costumes
