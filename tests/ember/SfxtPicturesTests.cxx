// The picker's picture store (src/ember/SfxtPictures) on game folders the test builds, with a fake uploader: the game's
// art read off the frame, a frame's decoding budget, what the game lacks shown as missing at once, the stage's card, an
// empty game folder, every texture let go when the device changes, and every picture warmed a few a frame.
#include <doctest/doctest.h>

#include "ArtFixtures.hxx"
#include "ember/SfxtPictures.hxx"
#include "ember/SfxtRoster.hxx"

#include <algorithm>
#include <chrono>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace sfxte;
using namespace art_fixtures;

namespace {

// Hands out numbered textures and remembers what it made and let go.
struct Textures {
	std::vector<ImTextureID> made, released;
	std::vector<std::pair<unsigned, unsigned>> sizes;
};

class FakeUploader final : public sf4e::ui::TextureUploader {
public:
	explicit FakeUploader(Textures& textures) : textures_(textures) {}
	ImTextureID Create(unsigned width, unsigned height, const unsigned char*, std::string&) override
	{
		textures_.made.push_back(static_cast<ImTextureID>(textures_.made.size() + 1));
		textures_.sizes.emplace_back(width, height);
		return textures_.made.back();
	}
	void Release(ImTextureID texture) override { textures_.released.push_back(texture); }

private:
	Textures& textures_;
};

std::string Code(int id)
{
	return roster::FighterAt(id)->code;
}

// The store once it has read the game's art, on frame 0 of device 1.
void AwaitArt(PictureStore& store, const PictureStore::MakeUploader& make)
{
	for (int i = 0; i < 5000 && !store.Art(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(1));
	REQUIRE(store.Art());
	store.BeginFrame(0, 1, make);
}

} // namespace

TEST_CASE("faces arrive a frame's budget at a time; a stage is its card; a new device lets every texture go")
{
	GameFolder game;
	std::vector<Entry> faces;
	for (int id = 0; id < 10; ++id) faces.push_back({"ws_face0" + std::to_string(id) + "_" + Code(id) + ".dds", MakeDds(128, 128, "DXT5")});
	game.Write("resource", "CMN/ui/common/chara_face/chara_face.emz", PackEmb(faces));
	game.Write("resource", "CMN/ui/pre_battle/stage_select/stage_image_08_UWZ.emz",
		PackEmz(PackEmb({{"stage_image_08_UWZ.dds", MakeDds(1024, 1024, "DXT1")}})));
	Textures textures;
	const PictureStore::MakeUploader make = [&textures] { return std::make_unique<FakeUploader>(textures); };
	std::vector<std::string> lines;
	PictureStore store(game.Root(), [&lines](const std::string& line) { lines.push_back(line); });
	AwaitArt(store, make);
	// The layouts are not in this game folder: the boards fall back, and the store says why.
	CHECK(store.Art()->problems.size() == 2u);
	CHECK(store.Art()->fighters.columns == 8);

	store.BeginFrame(1, 1, make);
	for (int id = 0; id < 10; ++id) {
		const sf4e::ui::SelectionImage face = store.Face(id);
		CAPTURE(id);
		CHECK(face.missing == false);
		CHECK((face.texture != 0) == (id < PictureStore::kFrameBudget));
	}
	// A fighter the archive has no face for is missing at once, at no cost.
	CHECK(store.Face(20).missing);
	CHECK(textures.made.size() == 8u);
	CHECK(textures.sizes.front() == std::pair<unsigned, unsigned>(128, 128));
	store.BeginFrame(2, 1, make);
	CHECK(store.Face(8).texture != 0);
	CHECK(store.Face(9).texture != 0);
	CHECK(store.Face(0).texture == textures.made[0]); // kept, not made again
	// A stage is its 16:9 card, halved to at most 320 across.
	store.BeginFrame(3, 1, make);
	const sf4e::ui::SelectionImage stage = store.Stage(roster::StageIdOf("UWZ"));
	REQUIRE(stage.texture != 0);
	CHECK(stage.width == 312);
	CHECK(stage.height == 176);
	CHECK(store.Stage(roster::StageIdOf("JUR")).missing);
	CHECK(store.RandomStage().missing);
	// The device changes: every texture goes, and comes back on the new one when asked for.
	const std::size_t made = textures.made.size();
	store.BeginFrame(4, 2, make);
	CHECK(textures.released.size() == made);
	CHECK(store.Face(0).texture == static_cast<ImTextureID>(made + 1));
}

TEST_CASE("a game folder with none of the pictures shows every one as missing, never as loading")
{
	GameFolder empty;
	Textures textures;
	const PictureStore::MakeUploader make = [&textures] { return std::make_unique<FakeUploader>(textures); };
	PictureStore store(empty.Root(), {});
	AwaitArt(store, make);
	for (int id = 0; id < roster::FighterCount(); ++id) CHECK(store.Face(id).missing);
	for (int stage = 0; stage < roster::StageCount(); ++stage) CHECK(store.Stage(stage).missing);
	CHECK(store.RandomStage().missing);
	CHECK(textures.made.empty());
}

TEST_CASE("warming decodes a few pictures a frame until every face and stage is ready, then says so once")
{
	GameFolder game;
	std::vector<Entry> faces;
	for (int id = 0; id < 10; ++id) faces.push_back({"ws_face0" + std::to_string(id) + "_" + Code(id) + ".dds", MakeDds(128, 128, "DXT5")});
	game.Write("resource", "CMN/ui/common/chara_face/chara_face.emz", PackEmb(faces));
	game.Write("resource", "CMN/ui/pre_battle/stage_select/stage_image_08_UWZ.emz",
		PackEmz(PackEmb({{"stage_image_08_UWZ.dds", MakeDds(1024, 1024, "DXT1")}})));
	Textures textures;
	const PictureStore::MakeUploader make = [&textures] { return std::make_unique<FakeUploader>(textures); };
	std::vector<std::string> lines;
	PictureStore store(game.Root(), [&lines](const std::string& line) { lines.push_back(line); });
	AwaitArt(store, make);
	const auto ready = [&lines] {
		return std::count_if(lines.begin(), lines.end(), [](const std::string& line) { return line.find("pictures ready") != std::string::npos; });
	};
	int frames = 0;
	std::size_t made = 0;
	while (frames < 100 && !ready()) {
		store.BeginFrame(++frames, 1, make);
		store.Prefetch();
		CHECK(textures.made.size() - made <= static_cast<std::size_t>(PictureStore::kPrefetchBudget));
		made = textures.made.size();
	}
	// Ten faces two a frame, then the one stage, and the frame that finds nothing left; whatever the game lacks is missing
	// at no cost.
	CHECK(frames == 8);
	CHECK(textures.made.size() == 11u);
	CHECK(ready() == 1);
	for (int id = 0; id < roster::FighterCount(); ++id) CHECK((store.Face(id).texture != 0 || store.Face(id).missing));
	store.BeginFrame(++frames, 1, make);
	store.Prefetch();
	CHECK(ready() == 1);
}
