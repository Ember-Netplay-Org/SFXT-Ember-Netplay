#pragma once

// The player's visit to the game's Customize editor (docs/design/EMBER_COSTUMES.md, "The editor journey"), as a pure
// state machine over what the game shows; SfxtCostumes.cxx feeds it each frame and carries out what it asks.
//
//   Opening    from the main menu, the mode is entered (MenuFlow's entry; with the visit's fighter chosen the mode opens
//              straight into the editor on them, CustomizeEditor.hxx), then the editor's own costume and slot pages
//              bring it to the player's costume and slot (the costumes the game offers there, its windows in step with
//              what it shows).
//   Editing    the player edits: the game has every input and Ember asks nothing, except that while the slot the
//              editor shows has no picture of its colours yet (Seen::pictureWanted), the editor's Back opens the
//              editor again rather than leaving the mode (Ask::reopen).
//   Picturing  the editor opened again by that Back (the game saved as it was left): its pages to the costume and slot
//              it was left on, the picture's presentation (Ask::pictureMode), a settle, the picture (Ask::grab), once
//              per visit; then Returning.
//   Returning  once the editor is left (the game saves as it is left; its Back leaves the mode too) or Ember's Leave()
//              (F10), the game's own Back, one press at a time, until the main menu takes input. F10's Back opens the
//              editor again for its picture as the player's does.
//
// No game code, no library: the tests drive it with made-up frames.

#include <cstdint>
#include <optional>
#include <string>

namespace sfxte::costumes {

// What the game shows on one frame, as far as a visit needs it.
enum class Place {
	MainMenu,    // the main menu takes input
	MenuLoading, // a main menu is built and takes no input yet: on the way back to it, not elsewhere
	Entering,    // Ember asked the main menu for the Customize mode; it is still up
	Customizing, // the mode runs: its editor, or its select (the game's own visit)
	Elsewhere,   // anything else: the boot, a battle, another of the game's modes
};
struct Seen {
	Place place = Place::Elsewhere;
	bool editorOpen = false;          // the editor ran this frame
	std::string fighter;              // the editor's fighter, when open
	int costume = -1, slot = -1;      // the editor's costume and edit slot, when open
	bool pictureWanted = false;       // the editor shows a custom slot whose colours have no picture yet
	std::uint32_t reopens = 0;        // the times an editor's Back opened the editor again (CustomizeEditor)
	bool grabbed = false;             // the picture asked for is taken, or could not be
};

// What a visit asks of the game on one frame.
struct Ask {
	bool enter = false;       // enter the Customize mode from the main menu
	std::uint32_t press = 0;  // one press of these menu buttons
	bool reopen = false;      // the editor's Back opens the editor again (for its picture) instead of leaving the mode
	bool pictureMode = false; // the editor shows the picture's presentation (CustomizeEditor SetPictureMode)
	bool grab = false;        // take the picture of what the editor shows, from this frame (once a visit)
};

// The editor on a fighter (three letters), a costume (0..2) and an edit slot (0..2).
struct EditorTarget {
	std::string fighter;
	int costume = 0;
	int slot = 0;
	bool operator==(const EditorTarget&) const = default;
};

// Why a visit to the editor did not start.
enum class EditRefusal {
	NotAtMainMenu, // the game is not at its main menu (a battle, a mode of its own)
	Ready,         // the player is Ready in a room: the look is fixed until they take it back
	MatchStarting, // the room is starting a match
	Busy,          // a visit is under way
	Unavailable,   // the game's editor cannot be reached (its hooks are not in, or no such fighter)
};
const char* Describe(EditRefusal refusal);

// How a visit ended: the fighter's record changed in the save (the editor saved), and the costume and edit slot of the
// edit: the ones the editor showed last (SfxtCostumes narrows it to a slot whose colours changed).
struct EditResult {
	EditorTarget asked;
	bool saved = false;
	int editedCostume = -1, editedSlot = -1;
};

// The player's seat as far as a visit cares: out of a room or seated and free to change their look, Ready (the look is
// fixed: the room refuses a change), or a match on its way.
enum class SeatState { Free, Ready, MatchStarting };

class EditorJourney {
public:
	enum class Stage { Idle, Opening, Editing, Picturing, Returning };
	static constexpr std::uint32_t kBack = 0x80; // the menu pads' bit
	static constexpr std::uint32_t kNextCostume = 0x200, kNextSlot = 0x800; // the editor's own (its window's next page)
	// A costume the editor does not reach in this many pages is not one it offers: the editor stays on its own.
	static constexpr int kCostumePresses = 3;
	// Frames between two Backs (an editor sub-window closes on one), between two pages (a costume loads in under 15
	// frames), between two entries.
	static constexpr int kPressEvery = 45, kShowEvery = 90, kEnterEvery = 240;
	// A visit that cannot reach the editor in this many frames is given up (back to the main menu).
	static constexpr int kOpenTimeoutFrames = 1200;
	// The editor counts as left once it has not run for this many frames (a costume's load or the game's own dialog
	// skips a frame or two of it).
	static constexpr int kClosedFrames = 20;
	// The picture waits this long on the costume and slot it shows (the model's load and its idle's first steps), as the
	// pass that took the package's pictures did.
	static constexpr int kSettleFrames = 100;

	// Start a visit from the main menu: `commits` is the save's commit count now (CustomizeData::CommitsSeen).
	std::optional<EditRefusal> Start(EditorTarget target, Place place, SeatState seat, std::uint32_t commits);
	// Ember's way out (F10): the editor is left as the game's Back leaves it (it saves); a picture under way is given up.
	void Leave();
	// One frame. The result once, when the visit is over: back at the main menu, or the game went elsewhere.
	std::optional<EditResult> Step(const Seen& seen, std::uint32_t commits, Ask& ask);

	Stage Now() const { return stage_; }
	// The game has the player's input: the editor or its way in and out (the shell stays hidden).
	bool Active() const { return stage_ != Stage::Idle; }

private:
	// Where the editor's own pages have brought it: still turning (or loading), on the costume and slot asked for, on
	// that slot of the costume it shows (its pages do not reach the one asked for), or on another fighter.
	enum class Paged { Paging, There, OtherCostume, OtherFighter };
	// The picture under way (Picturing): the costume and slot the editor was left on.
	struct PictureVisit {
		EditorTarget at;
		int settle = 0;         // frames on that costume and slot
		bool grabAsked = false;
	};

	Paged PageTo(const EditorTarget& to, const Seen& seen, Ask& ask);
	void Open(const Seen& seen, Ask& ask);
	void StartPicture();
	void Picture(const Seen& seen, Ask& ask);
	void EndPicture();
	bool Returned(const Seen& seen, Ask& ask);
	void Press(Ask& ask, std::uint32_t buttons, int every);

	Stage stage_ = Stage::Idle;
	EditorTarget target_;
	EditResult result_;
	std::uint32_t commits_ = 0;
	std::optional<std::uint32_t> reopens_; // Seen::reopens on the last frame (none before the visit's first)
	bool pictureDue_ = false;    // the player has had the editor and its picture is not taken (nor given up) yet
	bool pictureWanted_ = false; // Seen::pictureWanted on the last frame the editor ran (a skipped frame keeps it)
	std::optional<PictureVisit> picture_;
	int frames_ = 0;         // Opening, Picturing: frames so far; Editing: frames the editor has not run
	int wait_ = 0;           // frames before the next press or entry
	int costumePresses_ = 0; // next-costume pages turned towards the current PageTo target
};

} // namespace sfxte::costumes
