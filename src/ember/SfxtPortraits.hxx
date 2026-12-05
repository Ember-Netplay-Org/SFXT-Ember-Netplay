#pragma once

// Which of the game's pictures shows each fighter and stage in Ember's picker: the file (found through the layers,
// SfxtArtFiles), the entry inside it and the part of it to show. Pixels are not read here; the picker's picture store
// (SfxtPictures) decodes an entry it is named. The roles and their evidence are in docs/design/EMBER_PICKER.md, "Art":
//
//   Fighter Face      CMN/ui/common/chara_face/chara_face.emz   ws_face<NN>_<CODE>.dds   128x128 DXT5, the face
//                     cut out with a soft edge, looking ahead: the board's tiles
//   Fighter Seat1P/2P CMN/battle/chara/<CODE>/<CODE>.hud.emz    ch_face_1p.dds, _2p      128x128 BGRA, the battle
//                     HUD's portrait turned toward the other side (1P looks right): the team pane and a table's seats
//   Stage             CMN/ui/pre_battle/stage_select/stage_image_<NN>_<FILE>.emz, its one entry, 1024x1024 DXT1: the
//                     painted vista inside a brush stroke, shown as its 16:9 core (kStageCard)
//   Random stage      CMN/ui/pre_battle/stage_select/stage_select_selector.emz   stage_icon_RND_fg.dds, the game's own
//                     flaming question mark, 128x128 BGRA
//   Battle Class      CMN/ui/common/class_icon_tex/class_icon_tex.emz   class_icon_<class>.dds, the ten class emblems
//                     (SfxtRanks.hxx), 64x64 DXT1 with a 1-bit alpha: an #EMB as the Complete PC Fix has it
//   Gems              CMN/ui/common/gem_icon/gem_icon.emz       gemicon_<kind>.dds, 32x32: each category's round icon,
//                     the empty slot, the duration clock and the up and down arrows the game's gem text shows; and
//                     CMN/ui/battle/hud/cockpit_bottom.emz      gem_cmn.dds, 512x128 BGRA: the battle HUD's small
//                     slot pips, one per category and an empty one, 17x13 each (GemArt, the gem editor's pictures)
//
// <NN> is the game's own numbering of its pictures, which is not Ember's fighter id, so a face is found by its code in
// the archive's names, never by number. <FILE> is the stage's code in the picture files: the Cosmic Elevator is ELV in
// const.lua and GOE in its pictures (StageFileCode). The game has no larger picture of a fighter than these 128-pixel
// ones, and none per costume or colour: its select screen shows 3D models.
//
// No library ui headers and no roster: the standard library and SfxtArchive/SfxtArtFiles. No exceptions leave this
// module.

#include "ember/SfxtArchive.hxx"
#include "ember/SfxtArtFiles.hxx"

#include <array>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sfxte::art {

// The files, relative to a layer.
namespace files {
constexpr std::string_view kFaces = "CMN/ui/common/chara_face/chara_face.emz";
constexpr std::string_view kStageFolder = "CMN/ui/pre_battle/stage_select";
constexpr std::string_view kStageIcons = "CMN/ui/pre_battle/stage_select/stage_select_selector.emz";
constexpr std::string_view kFighterLayout = "CMN/ui/pre_battle/chara_select/selector_layout.emz";
constexpr std::string_view kStageLayout = "CMN/ui/pre_battle/stage_select/selector_layout.emz";
constexpr std::string_view kClassEmblems = "CMN/ui/common/class_icon_tex/class_icon_tex.emz";
constexpr std::string_view kGemIcons = "CMN/ui/common/gem_icon/gem_icon.emz";
constexpr std::string_view kGemHud = "CMN/ui/battle/hud/cockpit_bottom.emz";
// CMN/battle/chara/<CODE>/<CODE>.hud.emz
std::string HudArchive(std::string_view code);
} // namespace files

enum class FighterArt { Face, Seat1P, Seat2P };

// The gem editor's pictures: a category's icon (in the game's boost categories' order, then Assist), the empty slot, the
// duration clock, the up and down arrows, and a category's slot pip (likewise) and the empty pip.
enum class GemArt {
	Attack, Defense, Speed, Vitality, CrossGauge, Assist, Slot, Duration, Up, Down,
	PipAttack, PipDefense, PipSpeed, PipVitality, PipCrossGauge, PipAssist, PipEmpty,
};
constexpr int kGemArts = 17;
static_assert(static_cast<int>(GemArt::PipEmpty) + 1 == kGemArts, "a slot for every gem picture");

// A part of a picture in fractions of its width and height, as Ember's SelectionImage takes it (uvMin, uvMax), so it
// holds at any size the picture is decoded to.
struct UvRect {
	float u0 = 0, v0 = 0, u1 = 1, v1 = 1;
};
// The largest gem picture's side (the icons are 32x32).
constexpr int kGemArtSide = 32;
// A Battle Class emblem's canvas, which a mark is never drawn larger than from.
constexpr int kClassEmblemSide = 64;

// Every stage picture paints the same brush-stroke shape (x 288-1024, y 164-872 of its 1024x1024); the largest 16:9
// part of it that is opaque in all eleven is x 400-1024, y 296-648, which a stage card shows.
constexpr UvRect kStageCard{400 / 1024.f, 296 / 1024.f, 1.f, 648 / 1024.f};

// A picture: the file, the entry in it, and the part of it to show.
struct ArtRef {
	GameFile file;
	std::string entry;
	UvRect area;
};

// The stage's code in the game's picture files.
std::string_view StageFileCode(std::string_view code);

// The name of the numbered picture of `code` among `names`: "<prefix><two digits>_<code><suffix>", the first such in
// their order. ("ws_face", "SGT", ".dds") finds "ws_face07_SGT.dds".
std::optional<std::string> NumberedName(const std::vector<std::string>& names, std::string_view prefix,
	std::string_view code, std::string_view suffix);

// Every picture of a roster's fighters and stages, and of a product's ranks, in one game folder. The roster and the ranks
// are the caller's (SfxtRoster's codes in id order, SfxtRanks' emblem entries in class order), so this module and its
// tests need neither.
class ArtIndex {
public:
	// Reads the face archive's names and the stage folder's file names, and finds each fighter's HUD archive and the
	// stage-icon archive. Archives found by their file alone are not opened: one without the entry shows as a
	// picture that does not decode. A face archive that cannot be read leaves the faces out and is named in Problems().
	// `fighterCodes` and `stageCodes` are the game's codes ("RYU", "ELV") in id order; `emblemEntries` the class emblems'
	// entries in the emblem archive, in class order. The emblem archive, too, is found by its file alone.
	static ArtIndex Read(const std::filesystem::path& gameRoot, const std::vector<std::string>& fighterCodes,
		const std::vector<std::string>& stageCodes, const std::vector<std::string>& emblemEntries);

	// Null for an id past the codes given to Read, or a picture the game lacks.
	const ArtRef* Fighter(int fighter, FighterArt art) const;
	const ArtRef* Stage(int stage) const;
	const ArtRef* RandomStage() const;
	// The emblem of class `index` (of the entries given to Read), shown whole; null when the game has no emblem archive.
	const ArtRef* ClassEmblem(int index) const;
	// A gem picture; null when the game has no such archive.
	const ArtRef* Gem(GemArt art) const;
	// "<relative path>: <ArchiveError>" for each archive that exists and could not be read.
	const std::vector<std::string>& Problems() const { return problems_; }

private:
	struct FighterPictures {
		std::optional<ArtRef> face, seat1P, seat2P;
	};
	std::vector<FighterPictures> fighters_;
	std::vector<std::optional<ArtRef>> stages_;
	std::optional<ArtRef> randomStage_;
	std::vector<std::optional<ArtRef>> classEmblems_;
	std::array<std::optional<ArtRef>, kGemArts> gems_;
	std::vector<std::string> problems_;
};

} // namespace sfxte::art
