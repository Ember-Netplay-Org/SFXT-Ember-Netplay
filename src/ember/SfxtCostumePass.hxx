#pragma once

// The automatic pass (docs/design/EMBER_COSTUMES.md, "The pass"): one full-body picture of every fighter in every one of
// their costumes, in the costume's own colours, taken from the game's Customize editor while Ember's shell covers the
// screen. A pure scheduler over the CustomizeDriver: it runs only while it may (the shell is up at the main menu, no
// match is wanted, no visit of the player's), steps aside (back to the main menu) the moment it may not, and goes on
// with the next picture when it may again. What is done is what is in the cache folder; the cache belongs to one set of
// game data and one picture format (CacheStamp), so another data pack takes the pictures again.
//
// No game code, no library.

#include "ember/SfxtCustomizeFlow.hxx"

#include <cstddef>
#include <deque>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sfxte::costumes {

// One picture: a fighter (three letters) in a costume (0..2), its own colours.
struct LookKey {
	std::string fighter;
	int costume = 0;
	bool operator==(const LookKey&) const = default;
};
// Its file in the cache folder: "RYU-1.png" for costume 0.
std::string FileName(const LookKey& key);

// What the cache folder's pictures were taken from: the game data's fingerprint and the picture format (the box, the
// size, the presentation). One line each in stamp.txt; another stamp empties the folder.
struct CacheStamp {
	std::string gameData;
	int format = 0;
	bool operator==(const CacheStamp&) const = default;
};
std::string WriteStamp(const CacheStamp& stamp);
std::optional<CacheStamp> ReadStamp(std::string_view text);

class CostumePass {
public:
	// After the editor shows the look in picture mode: the model's white fade-in and the camera's move are done.
	static constexpr int kSettleFrames = 100;
	// A look the editor has not shown in this many frames is given up (logged; the next start tries it again).
	static constexpr int kLookTimeoutFrames = 1200;

	explicit CostumePass(std::vector<LookKey> todo);

	struct Frame {
		bool pictureMode = false;       // the editor's quiet presentation (CustomizeEditor::SetPictureMode)
		std::optional<LookKey> capture; // take this picture, from the frame the game is drawing on (Captured once taken)
	};
	// One frame. `mayRun`: the pass may hold the game now.
	Frame Step(bool mayRun, const Seen& seen, Ask& ask);
	// The picture asked for was taken (or could not be).
	void Captured(bool ok);
	// The picture asked for was not taken and is wanted again: the look is shown and settles before it is asked for anew
	// (the frames it was being taken from were left to the player's visit).
	void Retake();

	// The pass has the game in the Customize mode (the shell must say the main menu is in front, and a match must wait).
	bool HoldsGame() const { return holds_; }
	bool Finished() const { return todo_.empty() && !holds_; }
	std::size_t Left() const { return todo_.size(); }
	const std::vector<LookKey>& GivenUp() const { return givenUp_; }

private:
	void Next(bool taken);

	std::deque<LookKey> todo_;
	std::vector<LookKey> givenUp_;
	CustomizeDriver driver_{CustomizeDriver::Showing::ByCall};
	bool holds_ = false;
	bool captureAsked_ = false;
	int settled_ = 0;
	int frames_ = 0;
};

} // namespace sfxte::costumes
