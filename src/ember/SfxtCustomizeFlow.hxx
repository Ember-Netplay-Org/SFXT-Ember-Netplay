#pragma once

// Driving the game's Customize mode from Ember (docs/design/EMBER_COSTUMES.md, "The editor journey"), as pure state
// machines over what the game shows; SfxtCostumes.cxx feeds them each frame and carries out what they ask.
//
//   CustomizeDriver  gets the game to one place: the editor on a fighter, costume and edit slot, or the main menu. From
//                    the main menu it enters the mode (MenuFlow's entry), hands the select the fighter and confirms it,
//                    leaves an editor on another fighter for the select, shows the costume and slot; and back out with
//                    the game's own Back, one press at a time, until the main menu is built. It shows a costume and slot
//                    either by the editor manager's own call (any costume: the pass, which only looks) or by the
//                    editor's own costume and slot presses (the costumes the game offers there, its windows in step
//                    with what it shows: a visit, where the player edits).
//   EditorJourney    the player's visit: the driver opens the editor on their fighter, the player edits (the game has
//                    every input), and once the editor is left (the game saves as it is left) the driver goes back to the
//                    main menu, where the shell takes over again. Leave() is Ember's way out (F10).
//
// No game code, no library: the tests drive them with made-up frames.

#include <cstdint>
#include <optional>
#include <string>

namespace sfxte::costumes {

// What the game shows on one frame, as far as the driver needs it.
enum class Place {
	MainMenu,    // the main menu takes input
	MenuLoading, // a main menu is built and takes no input yet: on the way back to it, not elsewhere
	Entering,    // Ember asked the main menu for the Customize mode; it is still up
	Customizing, // the mode runs: its select (the editor closed) or its editor
	Elsewhere,   // anything else: the boot, a battle, another of the game's modes
};
struct Seen {
	Place place = Place::Elsewhere;
	bool editorOpen = false;          // the editor ran this frame
	std::string fighter;              // the editor's fighter, when open
	int costume = -1, slot = -1;      // the editor's costume and edit slot, when open
	std::uint32_t handedOver = 0;     // how many times the select has handed the editor Ember's fighter
};

// What the driver asks of the game on one frame.
struct Ask {
	bool enter = false;                 // enter the Customize mode from the main menu
	std::optional<std::string> fighter; // the fighter the select hands over from now on ("": none)
	std::uint32_t press = 0;            // one press of these menu buttons
	std::optional<int> costume, slot;   // show this costume and edit slot by the manager's call (both or neither)
	// Not a request: this step gave the player the editor (EditorJourney: the driver reached the asked costume and slot),
	// so the caller can say what it shows.
	bool editorHandedOver = false;
};

// The editor on a fighter (three letters), a costume (0..2) and an edit slot (0..2).
struct EditorTarget {
	std::string fighter;
	int costume = 0;
	int slot = 0;
	bool operator==(const EditorTarget&) const = default;
};

enum class Progress {
	Working, // on its way
	Reached, // the game shows what was wanted
	Blocked, // the game is elsewhere (a battle, its own mode): nothing to do from here
};

class CustomizeDriver {
public:
	static constexpr std::uint32_t kConfirm = 0x40, kBack = 0x80; // the menu pads' bits
	static constexpr std::uint32_t kNextCostume = 0x200, kNextSlot = 0x800; // the editor's own (its window's next page)
	// How the editor is brought to a costume and slot.
	enum class Showing { ByCall, ByPresses };
	// By presses, a costume the editor does not reach in this many is not one it offers: the editor stays on its own.
	static constexpr int kCostumePresses = 3;

	explicit CustomizeDriver(Showing showing) : showing_(showing) {}
	// Frames between two presses (an editor sub-window closes on one Back; the select's confirm loads the editor in
	// about 20 frames), between two costume requests (a costume loads in under 15 frames), between two entries.
	static constexpr int kPressEvery = 45, kShowEvery = 90, kEnterEvery = 240;
	// After the select handed the fighter over, the editor's load: no confirm meanwhile.
	static constexpr int kLoadFrames = 240;

	void Want(EditorTarget target);
	void WantMainMenu();
	Progress Step(const Seen& seen, Ask& ask);

private:
	Showing showing_;
	std::optional<EditorTarget> target_; // none: the main menu
	int wait_ = 0;                       // frames before the next press, request or entry
	std::uint32_t handedOver_ = 0;       // Seen::handedOver when the select was last confirmed
	int costumePresses_ = 0;             // ByPresses: next-costume presses made for this target
};

// Why a visit to the editor did not start.
enum class EditRefusal {
	NotAtMainMenu, // the game is not at its main menu (a battle, a mode of its own)
	Ready,         // the player is Ready in a room: the look is fixed until they take it back
	MatchStarting, // the room is starting a match
	Busy,          // a visit is under way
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
	// A visit that cannot reach the editor in this many frames is given up (the driver goes back to the main menu).
	static constexpr int kOpenTimeoutFrames = 1200;
	// The editor counts as left once it has not run for this many frames (a costume's load or the game's own dialog
	// skips a frame or two of it).
	static constexpr int kClosedFrames = 20;

	// Start a visit from the main menu or the mode Ember entered: `commits` is the save's commit count now
	// (CustomizeData::CommitsSeen).
	std::optional<EditRefusal> Start(EditorTarget target, Place place, SeatState seat, std::uint32_t commits);
	// Ember's way out (F10): the editor is left as the game's Back leaves it (it saves).
	void Leave();
	// One frame. The result once, when the visit is back at the main menu.
	std::optional<EditResult> Step(const Seen& seen, std::uint32_t commits, Ask& ask);

	Stage Now() const { return stage_; }
	// The game has the player's input: the editor or its way in and out (the shell stays hidden).
	bool Active() const { return stage_ != Stage::Idle; }

private:
	Stage stage_ = Stage::Idle;
	CustomizeDriver driver_{CustomizeDriver::Showing::ByPresses};
	EditResult result_;
	// The player edits in the game's own windows: the editor is brought to their costume and slot by its own presses.
	std::uint32_t commits_ = 0;
	int frames_ = 0; // Opening: frames so far; Editing: frames the editor has not run
};

} // namespace sfxte::costumes
