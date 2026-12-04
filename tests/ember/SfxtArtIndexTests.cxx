// Where the picker's pictures are (src/ember/SfxtArtFiles, SfxtPortraits): the patch layer over the resource layer,
// paths that would leave a layer, the numbered entry of a code, the stage whose pictures carry another code, and the
// whole index over a game folder the test builds, including an archive that cannot be read.
#include <doctest/doctest.h>

#include "ArtFixtures.hxx"
#include "ember/SfxtArtFiles.hxx"
#include "ember/SfxtPortraits.hxx"

#include <string>
#include <vector>

using namespace sfxte::art;
using namespace art_fixtures;

TEST_CASE("a file is read from the patch layer before the resource layer")
{
	GameFolder game;
	game.Write("resource", "CMN/ui/a.emz", Text("resource"));
	game.Write("patch", "CMN/ui/a.emz", Text("patch"));
	game.Write("resource", "CMN/ui/b.emz", Text("resource"));
	game.Write("patch", "CMN/ui/c.emz", Text("patch"));

	const auto a = Locate(game.Root(), "CMN/ui/a.emz");
	REQUIRE(a);
	CHECK(a->layer == Layer::Patch);
	CHECK(a->path == game.Root() / "patch" / "CMN" / "ui" / "a.emz");
	CHECK(Locate(game.Root(), "CMN/ui/b.emz")->layer == Layer::Resource);
	CHECK(Locate(game.Root(), "CMN/ui/c.emz")->layer == Layer::Patch);
	CHECK_FALSE(Locate(game.Root(), "CMN/ui/d.emz"));
	// A folder is not a file.
	CHECK_FALSE(Locate(game.Root(), "CMN/ui"));
}

TEST_CASE("a path that would leave its layer is refused")
{
	GameFolder game;
	game.Write("resource", "CMN/x.emz", Text("x"));
	game.Write("resource", "../outside.emz", Text("x"));
	CHECK(Locate(game.Root(), "CMN/x.emz"));
	for (const char* path : {"", "/CMN/x.emz", "../outside.emz", "CMN/../CMN/x.emz", "CMN/./x.emz", "CMN//x.emz",
		     "CMN\\x.emz", "CMN/x.emz/", "C:/CMN/x.emz", "CMN/x .emz"})
		CHECK_MESSAGE(!Locate(game.Root(), path), path);
	CHECK(FilesIn(game.Root(), "..").empty());
}

TEST_CASE("a folder's files: one per name, the patch layer's first, sorted, no folders")
{
	GameFolder game;
	game.Write("resource", "CMN/s/stage_image_02_GOE.emz", Text("r"));
	game.Write("resource", "CMN/s/stage_image_01_JUR.emz", Text("r"));
	game.Write("patch", "CMN/s/stage_image_01_JUR.emz", Text("p"));
	game.Write("resource", "CMN/s/selector_layout.emz", Text("r"));
	std::filesystem::create_directories(game.Root() / "patch" / "CMN" / "s" / "stage_image_03_DET.emz");

	const auto files = FilesIn(game.Root(), "CMN/s");
	REQUIRE(files.size() == 3);
	CHECK(files[0].path.filename() == "selector_layout.emz");
	CHECK(files[1].path.filename() == "stage_image_01_JUR.emz");
	CHECK(files[1].layer == Layer::Patch);
	CHECK(files[2].path.filename() == "stage_image_02_GOE.emz");
	CHECK(files[2].layer == Layer::Resource);
	CHECK(FilesIn(game.Root(), "CMN/none").empty());
}

TEST_CASE("the numbered entry of a code")
{
	const std::vector<std::string> names = {"chara_face_mgr.gfx", "ws_face7_SGT.dds", "ws_face07_SGTX.dds", "ws_face07_SGT.png",
		"ws_faceAB_SGT.dds", "ws_face07_SGT.dds", "ws_face99_SGT.dds", "ws_face00_RYU.dds"};
	CHECK(NumberedName(names, "ws_face", "SGT", ".dds") == "ws_face07_SGT.dds");
	CHECK(NumberedName(names, "ws_face", "RYU", ".dds") == "ws_face00_RYU.dds");
	CHECK_FALSE(NumberedName(names, "ws_face", "KEN", ".dds"));
	CHECK_FALSE(NumberedName(names, "ws_name", "RYU", ".dds"));
	CHECK(NumberedName({"stage_image_08_UWZ.emz"}, "stage_image_", "UWZ", ".emz") == "stage_image_08_UWZ.emz");
}

TEST_CASE("the Cosmic Elevator's pictures are filed as GOE")
{
	CHECK(StageFileCode("ELV") == "GOE");
	CHECK(StageFileCode("JUR") == "JUR");
	CHECK(StageFileCode("PDB") == "PDB");
}

TEST_CASE("the index finds every picture of a roster in a game folder")
{
	GameFolder game;
	game.Write("resource", files::kFaces,
		PackEmb({{"chara_face_mgr.gfx", Text("CFX")}, {"ws_face00_RYU.dds", MakeDds(4, 4, "DXT5")},
			{"ws_face19_MGM.dds", MakeDds(4, 4, "DXT5")}}));
	game.Write("resource", "CMN/ui/pre_battle/stage_select/stage_image_01_JUR.emz", Text("r"));
	game.Write("patch", "CMN/ui/pre_battle/stage_select/stage_image_01_JUR.emz", Text("p"));
	game.Write("resource", "CMN/ui/pre_battle/stage_select/stage_image_02_GOE.emz", Text("r"));
	game.Write("resource", files::kStageIcons, PackEmz(PackEmb({{"stage_icon_RND_fg.dds", MakeDds(4, 4)}})));
	game.Write("resource", files::HudArchive("RYU"), Text("hud"));
	game.Write("patch", files::HudArchive("MGM"), Text("hud"));

	const ArtIndex index = ArtIndex::Read(game.Root(), {"RYU", "MGM", "KEN"}, {"TRN", "JUR", "ELV"}, {});
	CHECK(index.Problems().empty());

	const ArtRef* face = index.Fighter(0, FighterArt::Face);
	REQUIRE(face);
	CHECK(face->entry == "ws_face00_RYU.dds");
	CHECK(face->file.layer == Layer::Resource);
	CHECK(face->file.path.filename() == "chara_face.emz");
	CHECK(index.Fighter(1, FighterArt::Face)->entry == "ws_face19_MGM.dds");
	CHECK_FALSE(index.Fighter(2, FighterArt::Face));

	CHECK(index.Fighter(0, FighterArt::Seat1P)->entry == "ch_face_1p.dds");
	CHECK(index.Fighter(0, FighterArt::Seat2P)->entry == "ch_face_2p.dds");
	CHECK(index.Fighter(0, FighterArt::Seat1P)->file.path.filename() == "RYU.hud.emz");
	CHECK(index.Fighter(1, FighterArt::Seat2P)->file.layer == Layer::Patch);
	CHECK_FALSE(index.Fighter(2, FighterArt::Seat1P));

	CHECK_FALSE(index.Stage(0));
	const ArtRef* jungle = index.Stage(1);
	REQUIRE(jungle);
	CHECK(jungle->file.layer == Layer::Patch);
	CHECK(jungle->entry == "stage_image_01_JUR.dds");
	CHECK(index.Stage(2)->file.path.filename() == "stage_image_02_GOE.emz");
	CHECK(index.Stage(2)->entry == "stage_image_02_GOE.dds");
	// A stage card shows the painted core, 16:9; every other picture is shown whole.
	CHECK(jungle->area.u0 == doctest::Approx(400 / 1024.0));
	CHECK(jungle->area.v1 == doctest::Approx(648 / 1024.0));
	const UvRect card = jungle->area;
	CHECK((card.u1 - card.u0) / (card.v1 - card.v0) == doctest::Approx(16 / 9.0).epsilon(0.01));
	CHECK(face->area.u0 == 0.f);
	CHECK(face->area.v1 == 1.f);
	REQUIRE(index.RandomStage());
	CHECK(index.RandomStage()->entry == "stage_icon_RND_fg.dds");
	CHECK(index.RandomStage()->area.u1 == 1.f);

	CHECK_FALSE(index.Fighter(-1, FighterArt::Face));
	CHECK_FALSE(index.Fighter(3, FighterArt::Face));
	CHECK_FALSE(index.Stage(3));
}

TEST_CASE("a face archive that cannot be read leaves the faces out and says so")
{
	GameFolder game;
	Bytes broken = PackEmb({{"ws_face00_RYU.dds", MakeDds(4, 4, "DXT5")}});
	PutWord(broken, 12, 0xFFFF);
	game.Write("resource", files::kFaces, broken);
	game.Write("resource", files::HudArchive("RYU"), Text("hud"));

	const ArtIndex index = ArtIndex::Read(game.Root(), {"RYU"}, {"JUR"}, {});
	REQUIRE(index.Problems().size() == 1);
	CHECK(index.Problems()[0] == std::string(files::kFaces) + ": corrupt");
	CHECK_FALSE(index.Fighter(0, FighterArt::Face));
	CHECK(index.Fighter(0, FighterArt::Seat1P));
	CHECK_FALSE(index.Stage(0));
	CHECK_FALSE(index.RandomStage());

	game.Write("patch", files::kFaces, Text("#BL,RYU"));
	CHECK(ArtIndex::Read(game.Root(), {"RYU"}, {"JUR"}, {}).Problems()[0] == std::string(files::kFaces) + ": not an archive");
}

TEST_CASE("an empty game folder has no pictures and no problems")
{
	GameFolder game;
	const ArtIndex index = ArtIndex::Read(game.Root(), {"RYU"}, {"JUR"}, {});
	CHECK(index.Problems().empty());
	CHECK_FALSE(index.Fighter(0, FighterArt::Face));
	CHECK_FALSE(index.Fighter(0, FighterArt::Seat2P));
	CHECK_FALSE(index.Stage(0));
	CHECK_FALSE(index.RandomStage());
}

TEST_CASE("a Battle Class emblem is an entry of the emblem archive the game reads, shown whole")
{
	GameFolder game;
	const std::vector<std::string> emblems = {"class_icon_d.dds", "class_icon_gm.dds"};
	CHECK_FALSE(ArtIndex::Read(game.Root(), {"RYU"}, {"JUR"}, emblems).ClassEmblem(0));
	game.Write("resource", files::kClassEmblems, PackEmb({{"class_icon_d.dds", MakeDds(4, 4, "DXT1")}}));
	const ArtIndex index = ArtIndex::Read(game.Root(), {"RYU"}, {"JUR"}, emblems);
	const ArtRef* d = index.ClassEmblem(0);
	REQUIRE(d);
	CHECK(d->file.layer == Layer::Resource);
	CHECK(d->file.path.filename() == "class_icon_tex.emz");
	CHECK(d->entry == "class_icon_d.dds");
	CHECK(d->area.u0 == 0.f);
	CHECK(d->area.v1 == 1.f);
	// Found by the file alone: an entry the archive lacks shows as a picture that does not decode.
	CHECK(index.ClassEmblem(1)->entry == "class_icon_gm.dds");
	CHECK_FALSE(index.ClassEmblem(-1));
	CHECK_FALSE(index.ClassEmblem(2));
	// The patch layer's copy wins, as the game reads it.
	game.Write("patch", files::kClassEmblems, PackEmb({{"class_icon_gm.dds", MakeDds(4, 4, "DXT1")}}));
	CHECK(ArtIndex::Read(game.Root(), {"RYU"}, {"JUR"}, emblems).ClassEmblem(1)->file.layer == Layer::Patch);
}
