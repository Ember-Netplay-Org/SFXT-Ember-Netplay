#pragma once

// The costume pictures on disk (docs/design/EMBER_COSTUMES.md, "The pass" and "The framing rule"), all under
// `<settings>\looks\`:
//   <CODE>-<costume>.src.png  the source grab the pass took (preview::kSourceBox: the editor's whole model side)
//   backdrop.png              the editor's backdrop, the per-pixel mode of the grabs (preview::Backdrop), once the pass
//                             has taken every look
//   <CODE>-<costume>.png      the picture the picker shows: the figure fitted by the framing rule (preview::FitFigure),
//                             or, before the backdrop is known, the standing frame at the model's place
//   stamp.txt, crop.txt       the game data and grab format (another empties the folder), and the framing rule's
//                             version (another recrops every picture from its source: seconds, not a pass)
// Bounded (kFolderLimit). Game thread.

#include "ember/SfxtCostumePass.hxx"
#include "preview/PreviewImage.hxx"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace sfxte::costumes {

// The grabs' format: the source box and size, the editor's presentation. Another takes every look again.
constexpr int kGrabFormat = 2;
// The folder holds at most this much; nothing more is written past it (155 sources and pictures take about 70 MB).
constexpr std::uintmax_t kFolderLimit = 128ull << 20;

// The stamp of this game's data and the grab format; none until the game data's fingerprint has been read.
std::optional<CacheStamp> GameStamp();
// Opens the folder for `stamp` (emptied and stamped again when it holds another's), notes the looks taken, and marks
// every picture for recropping when it was framed by another rule.
void OpenLooks(const CacheStamp& stamp);
// A look whose source grab is in the folder.
bool HasLook(const LookKey& key);
// The picture of `fighter` (a roster id) in `costume`, once its look is taken.
std::optional<std::filesystem::path> PictureFile(int fighter, int costume);
// Grows each time pictures are written again (a recrop): the picker lets its decoded ones go.
std::uint32_t PicturesRevision();
// Keeps `grab` (the frame's source box) as `key`'s source and writes its picture; false with the reason in *why.
bool WriteLook(const LookKey& key, const sfxt::preview::Bgra& grab, std::string* why);
// How many looks the folder holds.
std::size_t LookCount();

// Once every look of `all` is taken: the backdrop from their grabs (when the folder has none) and every picture framed
// by the rule, `perCall` of them each call. Call each frame the pass is done; true while there is work left.
bool FrameLooks(const std::vector<LookKey>& all, int perCall);

} // namespace sfxte::costumes
