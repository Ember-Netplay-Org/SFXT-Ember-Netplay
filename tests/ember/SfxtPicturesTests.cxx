// The picker's picture store (src/ember/SfxtPictures) on game folders the test builds, with a fake uploader: the game's
// art read off the frame, pictures decoded off the frame and made textures at the next frames, what the game lacks
// shown as missing at once, the stage's card, an empty game folder, every texture let go when the device changes, and
// every picture warmed.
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

// The store once a frame has taken the game's art from the decoder (frames 0, -1, -2 ... of device 1, so the test's own
// frames count up from 1).
void AwaitArt(PictureStore& store, const PictureStore::MakeUploader& make)
{
	for (int frame = 0; frame > -5000 && !store.Art(); --frame) {
		store.BeginFrame(frame, 1, make);
		if (!store.Art()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	REQUIRE(store.Art());
}

// Frames (a millisecond apart, from `frame` on, of device `generation`) until `ready` holds, at most five seconds' worth;
// the frames it took.
template <typename Ready>
int FramesUntil(PictureStore& store, const PictureStore::MakeUploader& make, int& frame, unsigned generation, Ready ready)
{
	int frames = 0;
	while (!ready() && frames < 5000) {
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
		store.BeginFrame(++frame, generation, make);
		++frames;
	}
	REQUIRE(ready());
	return frames;
}

} // namespace

TEST_CASE("faces are decoded off the frame and arrive at the next frames; a stage is its card; a new device lets every texture go")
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

	int frame = 1;
	store.BeginFrame(frame, 1, make);
	// Asked for: loading (neither a texture nor missing), and no texture is made inside the frame that asks.
	for (int id = 0; id < 10; ++id) {
		const sf4e::ui::SelectionImage face = store.Face(id);
		CAPTURE(id);
		CHECK(face.missing == false);
		CHECK(face.texture == 0);
	}
	CHECK(textures.made.empty());
	// A fighter the archive has no face for is missing at once.
	CHECK(store.Face(20).missing);
	FramesUntil(store, make, frame, 1, [&] { return textures.made.size() == 10u; });
	CHECK(textures.sizes.front() == std::pair<unsigned, unsigned>(128, 128));
	for (int id = 0; id < 10; ++id) CHECK(store.Face(id).texture != 0);
	CHECK(store.Face(0).texture == textures.made[0]); // kept, not made again
	CHECK(textures.made.size() == 10u);
	// A stage is its 16:9 card, halved to at most 320 across.
	const int uwz = roster::StageIdOf("UWZ");
	CHECK(store.Stage(uwz).texture == 0);
	FramesUntil(store, make, frame, 1, [&] { return store.Stage(uwz).texture != 0; });
	const sf4e::ui::SelectionImage stage = store.Stage(uwz);
	CHECK(stage.width == 312);
	CHECK(stage.height == 176);
	CHECK(store.Stage(roster::StageIdOf("JUR")).missing);
	CHECK(store.RandomStage().missing);
	// The device changes: every texture goes, and comes back on the new one when asked for.
	const std::size_t made = textures.made.size();
	store.BeginFrame(++frame, 2, make);
	CHECK(textures.released.size() == made);
	CHECK(store.Face(0).texture == 0);
	FramesUntil(store, make, frame, 2, [&] { return store.Face(0).texture != 0; });
	CHECK(store.Face(0).texture == static_cast<ImTextureID>(made + 1));
}

TEST_CASE("a frame makes textures for at most its budget, and at least one")
{
	GameFolder game;
	std::vector<Entry> faces;
	for (int id = 0; id < 10; ++id) faces.push_back({"ws_face0" + std::to_string(id) + "_" + Code(id) + ".dds", MakeDds(128, 128, "DXT5")});
	game.Write("resource", "CMN/ui/common/chara_face/chara_face.emz", PackEmb(faces));
	Textures textures;
	// Each texture takes twice the frame's whole budget: one a frame.
	struct SlowUploader final : sf4e::ui::TextureUploader {
		explicit SlowUploader(Textures& t) : textures(t) {}
		ImTextureID Create(unsigned width, unsigned height, const unsigned char*, std::string&) override
		{
			std::this_thread::sleep_for(2 * PictureStore::kUploadBudget);
			textures.made.push_back(static_cast<ImTextureID>(textures.made.size() + 1));
			textures.sizes.emplace_back(width, height);
			return textures.made.back();
		}
		void Release(ImTextureID texture) override { textures.released.push_back(texture); }
		Textures& textures;
	};
	const PictureStore::MakeUploader make = [&textures] { return std::make_unique<SlowUploader>(textures); };
	PictureStore store(game.Root(), {});
	AwaitArt(store, make);
	int frame = 1;
	store.BeginFrame(frame, 1, make);
	for (int id = 0; id < 10; ++id) store.Face(id);
	CHECK(textures.made.empty());
	// However many the decoder has finished, a frame makes one.
	std::size_t made = 0;
	FramesUntil(store, make, frame, 1, [&] {
		CHECK(textures.made.size() - made <= 1u);
		made = textures.made.size();
		return made == 10u;
	});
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

TEST_CASE("warming asks for every face and stage, and says once that they are ready")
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
	int frame = 0;
	FramesUntil(store, make, frame, 1, [&] {
		store.Prefetch();
		return ready() > 0;
	});
	// Ten faces and the one stage made; whatever the game lacks is missing at no cost.
	CHECK(textures.made.size() == 11u);
	CHECK(ready() == 1);
	for (int id = 0; id < roster::FighterCount(); ++id) CHECK((store.Face(id).texture != 0 || store.Face(id).missing));
	store.BeginFrame(++frame, 1, make);
	store.Prefetch();
	CHECK(ready() == 1);
}

TEST_CASE("a Battle Class emblem is read from the game's emblem archive and cut to its painted shape")
{
	GameFolder game;
	// The bottom right 4x4 block of an 8x8 DXT1 painted, the rest transparent black (three-colour blocks, index 3).
	const Bytes clear{0, 0, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}, red{0, 0xF8, 0, 0xF8, 0, 0, 0, 0};
	Bytes dds = MakeDds(8, 8, "DXT1");
	dds.resize(128);
	for (const Bytes* block : {&clear, &clear, &clear, &red}) dds.insert(dds.end(), block->begin(), block->end());
	game.Write("resource", "CMN/ui/common/class_icon_tex/class_icon_tex.emz", PackEmb({{"class_icon_b.dds", dds}}));
	Textures textures;
	const PictureStore::MakeUploader make = [&textures] { return std::make_unique<FakeUploader>(textures); };
	PictureStore store(game.Root(), {});
	AwaitArt(store, make);
	int frame = 1;
	store.BeginFrame(frame, 1, make);
	// B is band 5's class (index 4): loading, then its 4x4 of paint.
	CHECK(store.Emblem(4).texture == 0);
	CHECK_FALSE(store.Emblem(4).missing);
	FramesUntil(store, make, frame, 1, [&] { return store.Emblem(4).texture != 0; });
	CHECK(store.Emblem(4).width == 4);
	CHECK(store.Emblem(4).height == 4);
	// D is not in this archive: the entry does not decode, so it is missing once the decoder is done with it.
	store.Emblem(0);
	FramesUntil(store, make, frame, 1, [&] { return store.Emblem(0).missing; });
	// No such class: missing at once.
	CHECK(store.Emblem(10).missing);
	CHECK(store.Emblem(-1).missing);

	GameFolder empty;
	PictureStore none(empty.Root(), {});
	AwaitArt(none, make);
	CHECK(none.Emblem(4).missing);
}
