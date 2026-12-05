#pragma once

// The player's visit to the game's Customize editor (docs/design/EMBER_COSTUMES.md, "The editor journey"), as a pure
// state machine over what the game shows; SfxtCostumes.cxx feeds it each frame and carries out what it asks.
//
//   Opening    from the main menu, the mode is entered (MenuFlow's entry; with the visit's fighter chosen the mode opens
//              straight into the editor on them, CustomizeEditor.hxx), then the editor's own costume and slot pages
//              bring it to the player's costume and slot (the costumes the game offers there, its windows in step with
//              what it shows).
//   Editing    the player edits: the game has every input and Ember asks nothing.
//   Returning  once the editor is left (the game saves as it is left; its Back leaves the mode too) or Ember's Leave()
//              (F10), the game's own Back, one press at a time, until the main menu takes input.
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
};

// What a visit asks of the game on one frame.
struct Ask {
	bool enter = false;       // enter the Customize mode from the main menu
	std::uint32_t press = 0;  // one press of these menu buttons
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
	enum class Stage { Idle, Opening, Editing, Returning };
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

	// Start a visit from the main menu: `commits` is the save's commit count now (CustomizeData::CommitsSeen).
	std::optional<EditRefusal> Start(EditorTarget target, Place place, SeatState seat, std::uint32_t commits);
	// Ember's way out (F10): the editor is left as the game's Back leaves it (it saves).
	void Leave();
	// One frame. The result once, when the visit is over: back at the main menu, or the game went elsewhere.
	std::optional<EditResult> Step(const Seen& seen, std::uint32_t commits, Ask& ask);

	Stage Now() const { return stage_; }
	// The game has the player's input: the editor or its way in and out (the shell stays hidden).
	bool Active() const { return stage_ != Stage::Idle; }

private:
	void Open(const Seen& seen, Ask& ask);
	bool Returned(const Seen& seen, Ask& ask);
	void Press(Ask& ask, std::uint32_t buttons, int every);

	Stage stage_ = Stage::Idle;
	EditorTarget target_;
	EditResult result_;
	std::uint32_t commits_ = 0;
	int frames_ = 0;         // Opening: frames so far; Editing: frames the editor has not run
	int wait_ = 0;           // frames before the next press or entry
	int costumePresses_ = 0; // next-costume pages turned this visit
};

} // namespace sfxte::costumes
