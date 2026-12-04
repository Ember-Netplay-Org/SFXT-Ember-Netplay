#pragma once

// The game's own pictures as Ember's textures, for SFxT's picker and for the shared screens' fighter and stage pictures
// (SelectionArt's game members, SfxtSelection.cxx): each fighter's face, each stage's picture and the random stage's
// flaming question mark, read at run time from the player's game folder (SfxtPortraits, never shipped).
//
// The path has as few parts as SFxT's files allow: SfxtArchive reads the entry, SfxtDds decodes only the part a card
// shows (a stage is 312x176 of its 1024x1024 picture), and the library's TextureUploader (SelectionArtD3D9:
// D3DPOOL_MANAGED, one level, so a Reset keeps it) makes the texture. It does not go through the library's SelectionArt:
// the library this build uses opens no plain #EMB (the face archive is one; request L2, since landed on the library's
// branch), and SelectionArt would decode each 1 MB stage picture whole through WIC to keep a quarter of it. No worker
// decodes pictures, and no frame decodes many: while the shell is shown the store warms every picture the picker shows
// (Prefetch, a few a frame), so the board and the stage page open with nothing left to decode; a picture asked for
// before then is decoded within a frame's budget, and shows as loading until it is. Only the one-time reading of where
// everything is (the face archive's names, the stage folder, the two select boards) runs on a thread of its own,
// started with the store.
//
// Memory is bounded by the roster, not by a budget: at most 55 faces of 128x128 (64 KB each), the 10 Versus stages' cards
// of 312x176 (215 KB each) and the random stage's 128x128 mark, about 5.9 MB of texture in all; and by a count for the
// costumes' pictures (kLooksKept of 256x320, 3.9 MB), which are Ember's own files (the costume pass), not the game's.
//
// Game thread, inside the overlay's frame (the textures belong to the frame's device). The overlay keeps the one store
// (overlay::Pictures).

#include "ember/SfxtPortraits.hxx"
#include "ember/SfxtSelectLayout.hxx"

#include "ui/SelectionArt.hxx"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace sfxte {

// Everything read from the game's folder once: where each picture is, and the game's two select boards.
struct GameArt {
	art::ArtIndex pictures;
	art::Board fighters;
	art::Board stages;
	// "<file>: <why>" for each file that exists and could not be read, or a board that is not the game's.
	std::vector<std::string> problems;
};
GameArt ReadGameArt(const std::filesystem::path& gameRoot);

class PictureStore {
public:
	using MakeUploader = std::function<std::unique_ptr<sf4e::ui::TextureUploader>()>;
	using Logger = std::function<void(const std::string&)>;
	// Starts reading the game's art under `gameRoot` on a thread of its own.
	PictureStore(std::filesystem::path gameRoot, Logger log);
	~PictureStore();
	PictureStore(const PictureStore&) = delete;
	PictureStore& operator=(const PictureStore&) = delete;

	// Before the frame's first picture: the frame's number, and the device's generation (DeviceGeneration). A new
	// generation lets every texture of the old device go and takes `make`'s uploader for the new one.
	void BeginFrame(int frame, unsigned generation, const MakeUploader& make);
	// The game's art, or null while it is still being read.
	const GameArt* Art();

	// Each picture: its texture once decoded, `missing` when the game has none (or its file cannot be used), and neither
	// while it waits for a frame's budget.
	sf4e::ui::SelectionImage Face(int fighter);
	sf4e::ui::SelectionImage Stage(int stage);
	sf4e::ui::SelectionImage RandomStage();
	// A costume's full-body picture, from the file the costume pass wrote (SfxtCostumes::PictureFile; none: not taken
	// yet, which shows as loading, never as missing). Decoded on the frame it is first asked for, within the frame's
	// budget; at most kLooksKept stay decoded (the team page shows two fighters' costumes), the least recently drawn go.
	// `revision`: the pictures' (SfxtLookCache PicturesRevision); a decoded one of another revision is decoded again.
	sf4e::ui::SelectionImage Look(int fighter, int costume, const std::optional<std::filesystem::path>& file, std::uint32_t revision);
	// Decodes, within kPrefetchBudget, the next pictures the picker shows that are not decoded yet: every face, then
	// every Versus stage and Random's. Once all are, the archive kept for them goes, and the time they took is logged.
	void Prefetch();

	// A frame decodes at most this many units (a face is one, a stage four) and at least one picture; warming, fewer.
	static constexpr int kFrameBudget = 8;
	static constexpr int kPrefetchBudget = 2;
	// A costume's picture costs this many units (a 256x320 PNG); this many stay decoded (320 KB each).
	static constexpr int kLookCost = 4;
	static constexpr std::size_t kLooksKept = 12;

private:
	enum class Kind { Face, Stage, RandomStage, Look };
	struct Picture {
		ImTextureID texture = 0;
		int width = 0, height = 0;
		bool missing = false;
		int drawn = 0;              // the frame it was last asked for (a look's eviction)
		std::uint32_t revision = 0; // a look's file revision
	};
	// The picture, decoded now if the frame's spending stays within `budget`.
	sf4e::ui::SelectionImage Image(Kind kind, int id, int budget);
	// The picture decoded and uploaded; missing when it cannot be.
	Picture Load(const art::ArtRef& ref, int maxSide);
	Picture LoadLook(const std::filesystem::path& file);
	void ForgetOldestLook();
	void ReleaseAll();
	void Note(std::chrono::steady_clock::duration spent);

	Logger log_;
	std::future<GameArt> reading_;
	std::optional<GameArt> art_;
	std::unique_ptr<sf4e::ui::TextureUploader> uploader_;
	unsigned generation_ = 0;
	std::map<std::pair<Kind, int>, Picture> pictures_;
	// The archive read last, kept for the next picture from it (the faces are 55 entries of one archive).
	std::filesystem::path archivePath_;
	std::optional<art::Emb> archive_;
	// This frame's number and the units it has decoded.
	int frame_ = -1, spent_ = 0;
	// The warming, measured once: the frames that decoded a picture, the time spent decoding in all and in the busiest
	// frame.
	struct Timing {
		int frames = 0, lastFrame = -1, pictures = 0;
		std::chrono::steady_clock::duration total{}, thisFrame{}, busiest{};
		bool reported = false;
	} timing_;
};

} // namespace sfxte
