#pragma once

// The game's own pictures as Ember's textures, for SFxT's picker and for the shared screens' fighter and stage pictures
// (SelectionArt's game members, SfxtSelection.cxx): each fighter's face, each stage's picture and the random stage's
// flaming question mark, read at run time from the player's game folder (SfxtPortraits, never shipped).
//
// The path has as few parts as SFxT's files allow: SfxtArchive reads the entry, SfxtDds decodes only the part a card
// shows (a stage is 312x176 of its 1024x1024 picture), and the library's TextureUploader (SelectionArtD3D9:
// D3DPOOL_MANAGED, one level, so a Reset keeps it) makes the texture. It does not go through the library's SelectionArt:
// the library this build uses opens no plain #EMB (the face archive is one; request L2, since landed on the library's
// branch), and SelectionArt would decode each 1 MB stage picture whole through WIC to keep a quarter of it.
//
// No frame reads or decodes a picture: the store's decoder (a JobThread) reads and decodes each picture asked for, in the
// order asked, and the game thread only makes the textures of the decoded ones, within kUploadBudget of each frame (at
// least one, so it always moves on). A busy PC once spent 160-305 ms of a frame decoding eight pictures when the frame
// did that work itself. While the shell is shown the store warms every picture the picker shows (Prefetch), so the board
// and the stage page open with nothing left to decode; a picture asked for before it is ready shows as loading. The
// decoder's first job is the one-time reading of where everything is (the face archive's names, the stage folder, the
// two select boards).
//
// Memory is bounded by the roster, not by a budget: the roster's faces of 128x128 (64 KB each: 55 built in, at most 255 with custom fighters), the 11 stages' cards
// of 312x176 (215 KB each), the random stage's 128x128 mark and the ten Battle Class emblems of at most 64x64 (16 KB
// each), about 6 MB of texture in all with the built-in roster (at most 19 MB); and by a count for the
// costumes' pictures (kLooksKept of 256x320, 3.9 MB), which are Ember's own files (the costume pass), not the game's.
//
// Game thread, inside the overlay's frame (the textures belong to the frame's device), except the decoder's jobs. The
// overlay keeps the one store (overlay::Pictures).

#include "ember/JobThread.hxx"
#include "ember/SfxtPortraits.hxx"
#include "ember/SfxtSelectLayout.hxx"

#include "ui/SelectionArt.hxx"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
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
	// Starts the decoder, whose first job reads the game's art under `gameRoot`.
	PictureStore(std::filesystem::path gameRoot, Logger log);
	~PictureStore();
	PictureStore(const PictureStore&) = delete;
	PictureStore& operator=(const PictureStore&) = delete;

	// Before the frame's first picture: the frame's number, and the device's generation (DeviceGeneration). A new
	// generation lets every texture of the old device go and takes `make`'s uploader for the new one. A new frame takes
	// what the decoder finished: the game's art, and the textures of the pictures decoded since, within kUploadBudget.
	void BeginFrame(int frame, unsigned generation, const MakeUploader& make);
	// The game's art, or null until a frame has taken it from the decoder.
	const GameArt* Art() const;

	// Each picture: its texture once decoded, `missing` when the game has none (at once) or its file cannot be used, and
	// neither while the decoder has it (asked for at the first call).
	sf4e::ui::SelectionImage Face(int fighter);
	sf4e::ui::SelectionImage Stage(int stage);
	sf4e::ui::SelectionImage RandomStage();
	// The emblem of the Battle Class `classIndex` (0 to 9, SfxtRanks.hxx), cut to its painted shape; missing at once for
	// another index.
	sf4e::ui::SelectionImage Emblem(int classIndex);
	// A gem picture (art::GemArt): 32x32 icons and 17x13 pips, never prefetched (the gem pages ask for theirs).
	sf4e::ui::SelectionImage Gem(art::GemArt art);
	// A costume's full-body picture in its own colours or custom slot `customSlot`'s, from its file in the pictures'
	// folder (SfxtCostumes PictureFor; none: not taken yet, which shows as loading, never as missing). Asked of the
	// decoder the first time it is drawn; at most kLooksKept stay as textures (the team page shows two fighters'
	// costumes), the least recently drawn go. `revision`: the pictures' (SfxtLookCache PicturesRevision); a picture of
	// another revision, or from another file (a custom slot's other colours), is decoded again.
	sf4e::ui::SelectionImage Look(int fighter, int costume, std::optional<int> customSlot, const std::optional<std::filesystem::path>& file,
		std::uint32_t revision);
	// Asks the decoder for every picture the picker shows that is not ready: every face, then every stage and
	// Random's. Once all are, the archive the decoder kept for them goes, and the time they took is logged.
	void Prefetch();

	// A frame makes textures for at most this long (steady_clock, the QueryPerformanceCounter the frame lines use) and at
	// least one.
	static constexpr std::chrono::microseconds kUploadBudget{4000};
	// This many costume pictures stay as textures (256x320, 320 KB each).
	static constexpr std::size_t kLooksKept = 12;

private:
	enum class Kind { Face, Stage, RandomStage, Look, Emblem, Gem };
	// Which picture a look's texture was made from: the folder's revision and the file.
	struct LookVersion {
		std::uint32_t revision = 0;
		std::filesystem::path file;
		bool operator==(const LookVersion&) const = default;
	};
	using Key = std::pair<Kind, int>;
	struct Picture {
		ImTextureID texture = 0;
		int width = 0, height = 0;
		bool missing = false;
		bool loading = false;       // with the decoder (no texture yet; kept through a device change)
		int drawn = 0;              // the frame it was last asked for (a look's eviction)
		LookVersion version;        // a look's
	};
	// A picture the decoder is done with: its pixels (BGRA), or why there are none.
	struct Decoded {
		int width = 0, height = 0;
		std::vector<std::uint8_t> bgra;
		std::string failure; // empty when decoded
	};
	// The decoder's own state: the archive read last, kept for the next picture from it (the faces are 55 entries of one
	// archive). Its thread only.
	struct DecoderState;

	// The game's picture of a kind as it stands (not a Look); asked of the decoder the first time.
	sf4e::ui::SelectionImage Image(Kind kind, int id);
	// Hands the decoder a picture to read (`version`: a look's); its texture is made by the frame that takes it.
	void Ask(Key key, LookVersion version, std::function<Decoded()> decode);
	void Made(Key key, const LookVersion& version, const Decoded& decoded, std::chrono::steady_clock::duration took);
	void ForgetOldestLook();
	void ReleaseAll();

	Logger log_;
	std::optional<GameArt> art_;
	std::unique_ptr<sf4e::ui::TextureUploader> uploader_;
	unsigned generation_ = 0;
	std::map<Key, Picture> pictures_;
	JobThread decoder_;
	std::shared_ptr<DecoderState> decoderState_;
	bool warm_ = false; // every picture Prefetch warms is ready (and the decoder's archive let go)
	int frame_ = -1;
	// The warming, measured once: the pictures made, the frames that made one, the decoder's time in all, and the
	// textures' time in all and in the busiest frame.
	struct Timing {
		int frames = 0, pictures = 0;
		std::chrono::steady_clock::duration decoding{}, uploads{}, busiest{};
		bool reported = false;
	} timing_;
};

} // namespace sfxte
