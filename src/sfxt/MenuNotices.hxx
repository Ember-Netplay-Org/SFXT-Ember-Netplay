#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "MenuPad.hxx"

// The game's notices between the title and a main menu that takes input (UNLOCK, docs/design/online/NOTICES.md): the
// save's first-start questions, the DLC checks after the title's Start, and the main menu's own chain (the tutorial
// question, the patch notes, every unlock). While one is up the main menu takes no input, so a press meant for the
// menu answers the notice instead (the 2-PC M1 run of 2026-11-09: ID_DLG_UNL_0011 took FLOW's Down, Down, Confirm and
// the host landed on Versus). The rules here are plain code on the dialog ids and a view of the dialog manager;
// Match.cxx wires them to the game. FLOW (LobbyFlow.hxx) answers them while it takes the player to the lobby.
namespace sfxt::notices {

// How a notice is answered.
enum class Answer {
	Confirm, // OK (or Yes, the default button): every unlock, the patch notes, a DLC load notice, "create new save data?"
	Decline, // No: the first start's "Start Tutorial mode?" (Yes would leave for the tutorial)
	Wait,    // no button: it closes by itself ("Checking downloadable content...", "Saving content...", the AutoSave notice)
	Player,  // not one of ours: it waits for the player
};
// The buttons a dialog has: the low byte of DialogOpen's type (0x1202 an unlock, 0x81201 the tutorial question, 0x102
// a DLC load notice, 0x101 "create new save data?", 0x1400 "Checking downloadable content...").
enum class Buttons { None, YesNo, Ok, Other };
Buttons ButtonsOf(uint32_t type);

struct Rule {
	Answer answer;
	const char* what; // for the log: what the notice says, in a few words
};
// The rule for a dialog id and type. Known ids by name; an id we do not know is the player's, whatever its buttons.
Rule RuleFor(std::string_view id, uint32_t type);

// The button an answer presses: Confirm (0x40) for OK/Yes, Back (0x80) for No. The game's message box takes Up, Down,
// Confirm and Back once it is idle (MessageBoxWindow vf5, C 0x9DFBC0: state 3).
uint32_t PressFor(Answer answer);

// The dialog manager as the pad update reads it (C 0x40C6B0's object; Match.cxx).
struct DialogView {
	bool busy = false;       // a dialog is asked for, up or closing (manager +0x14 != 0)
	bool takesInput = false; // the shown dialog is idle and reads the pads (window +0x48 == 3)
	uint32_t handle = 0;     // the shown dialog's handle (window +0x64): DialogOpen's return
};

// Answers the notices it knows, one press at a time. Its caller asks only while answering is wanted (FLOW on its way,
// Flow::AnswersNotices).
class Answerer {
public:
	// The first press comes once the box has been idle kSettleFrames frames: on its first idle frames it lets a press
	// pass (the test PC's first start, 2026-11-09: every press on the first idle frame was lost, the one 90 frames later
	// answered). A press that did not close the notice is made again kRetryFrames later, at most kPresses in all.
	static constexpr int kSettleFrames = 20, kRetryFrames = 90, kPresses = 3;
	// DialogOpen returned handle for id (with its type). The newest open is the one the manager shows next.
	void Opened(std::string id, uint32_t type, uint32_t handle);
	// One pad frame: the button to press now (0 for none).
	uint32_t Frame(const DialogView& view);
	// The ids opened since the last call, in order ("none" when there were none); the main menu's ready line.
	std::string TakeSeen();
	// "notice: ..." log lines since the last call, oldest first.
	std::vector<std::string> TakeNotes();

private:
	struct Open {
		std::string id;
		uint32_t type = 0, handle = 0;
		Rule rule{Answer::Player, ""};
		int presses = 0, sincePress = 0;
		bool noted = false, gaveUp = false;
	};
	Open current_;
	bool any_ = false;
	std::string seen_;
	std::vector<std::string> notes_;
};

} // namespace sfxt::notices
