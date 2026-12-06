#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// Fast boot (docs/design/online/FAST_BOOT.md, BUILD_PLAN §3 FB): straight from the AutoSave notice to the title, one
// Start pressed there for the player, and the title's attract countdown frozen. The rules here are plain code on
// strings, bytes and pad devices; Match.cxx and Sidecar.cxx wire them to the game. Every name is the game's flow.emz
// state, kind or message.
namespace sfxt::fastboot {

// SFXT_FAST_BOOT: unset, empty or anything but "0" is on (the player's default; the e2e harness sets 1).
bool Enabled(const char* env);

// H1: the mode-flow row this lookup takes instead. AutoSave's `Transit Next` (on to LogoCapcom, the logos and the
// opening movie) becomes Opening's own `Transit Next` row, which goes to Title with the opening's fades.
struct Row {
	const char* message;
	const char* state;
	const char* kind;
};
bool SkipsIntro(const char* state, const char* kind, const char* message);
constexpr Row kIntroSkip{"Next", "Opening", "Transit"};

// Advertise leaves for the main menu (`Advertise Transit Next`) or an invitation (`Advertise Transit Invitation`):
// the boot is over, no more presses.
enum class Leave { No, MainMenu, Invitation };
Leave LeavesAdvertise(const char* state, const char* kind, const char* message);

// H2: one Start for the player at the title. The title states that wait for it (titleWait and vf38) call AtTitle
// every frame they run; the pad update takes the armed press. A missed press is armed again after kRearmFrames title
// frames, at most kMaxPresses in all. Once Advertise has left (Done) nothing is armed again, so the title a player
// reaches with main menu Back waits for its own Start.
class Press {
public:
	static constexpr int kRearmFrames = 10, kMaxPresses = 5;
	void AtTitle();
	bool Armed() const { return armed_; }
	// The pad update pressed it (on the pad PickPad chose).
	void Taken();
	void Done();
	bool Pending() const { return !done_; }
	int Presses() const { return presses_; }

private:
	bool armed_ = false, done_ = false;
	int presses_ = 0, sinceArm_ = 0;
};

// The menu pad the press goes on: the first of the four whose device is set (>= 0), -1 when none is.
int PickPad(const int (&devices)[4]);

// At the first title no menu pad has a device: the game gives one to the pad that a device's Start reaches first.
// Fast boot gives menu pad 0 a device itself, the one the player most likely holds: the connected one the player
// pressed last, else the first connected one that is not a keyboard or a mouse (by RTTI class name), else the first
// connected one. connected is the device's own status (vf7 == 0; FAST_BOOT_CHECK.md): the four XInput slots are always
// listed, and an empty slot 0 got the title's Start and with it the active controller (FAST_BOOT.md §7 risk 1).
// pressedLast: the XInput slot the player pressed last (pads/PadRecord), the only device whose presses the sidecar
// sees before the title. -1 when none is connected.
struct Device {
	std::string className;
	bool connected;
	bool pressedLast = false;
};
int PickDevice(const std::vector<Device>& devices);

// Whether a device's RTTI class name is one of the game's keyboards (DefaultKeyboardDevice, VirtualKeyboardDeviceA/B).
bool KeyboardClass(const char* className);

// The device the fight's local menu pad entry 0 takes (-1: leave it). `used` is the player's device for the menu's last
// input: the keyboard the pad update saw pressed, or a pad's game device index. The online fight reads entry 0
// (game/VersusLaunch gives each player record its side's index; PadIo::ReadLocal reads slot 0), which fast boot gave a pad
// at boot, and the launch never meets the game's title press that names the player's own device. The entry changes only
// when it holds another device.
int LocalFightDevice(int used, int entryDevice);

// The pick waits for the pads to be where they will stay: for the controller layer to place them (common/XInputLayer
// Settled), then, when it placed any, for the game to read every XInput slot once more, so a slot the layer answers
// reads connected (the game reads an empty slot on every fourth pad update, pads/PadRecord Reads). Called on each
// armed title frame; true from the frame the pick may happen.
class PadsPlaced {
public:
	bool Update(bool layerSettled, bool layerPlaced, const std::array<uint64_t, 4>& reads);

private:
	bool settled_ = false;
	std::array<uint64_t, 4> since_{};
};

// The game's own notices on the way to Ember (NOTICES.md 3-4; Kate, 2026-12-04: after the start a player never handles
// the game's menus): the save question a new player meets after Start at the title (Ember's own Documents start empty,
// Documents.hxx), the downloadable content notices, and on the first main menu the tutorial question and the notices of
// unlocks. Fast boot answers each the way a player who goes straight to Ember would: Yes to creating the save (the game
// makes its own), No to the tutorial, OK to the rest. One known notice is answered at a time, once its box is shown and
// idle (reading the pads) for kIdleFrames pad updates (a press on its first idle frame is lost, NOTICES.md 6), again after
// kRetryFrames if it is still idle, kMaxPresses in all; then it is the player's. Any other box is left to the player.
enum class Answer { Confirm, Decline };
struct Notice {
	const char* id;
	bool prefix; // the id starts with it
	Answer answer;
	const char* what;
};
constexpr Notice kNotices[] = {
	{"ID_DLG_SRG_0102", false, Answer::Confirm, "no save data: create it (Yes)"},
	{"ID_DLG_DLC_0001", false, Answer::Confirm, "downloadable content could not be loaded (OK)"},
	{"ID_DLG_DLC_0004", false, Answer::Confirm, "downloadable content not found, Customize reset (OK)"},
	{"ID_DLG_DLC_0100", false, Answer::Confirm, "Gem Units formatted (OK)"},
	{"ID_DLG_GAM_0100", false, Answer::Decline, "start Tutorial mode? (No)"},
	{"ID_DLG_GAM_0101", false, Answer::Confirm, "the tutorial is in the Challenge menu (OK)"},
	{"ID_TU1_DLG_", true, Answer::Confirm, "patch notes (OK)"},
	{"ID_DLG_UNL_", true, Answer::Confirm, "unlocked (OK)"},
};
// The box's buttons, the low byte of DialogOpen's type: none (it closes by itself), Yes/No, OK.
enum class Buttons { None = 0, YesNo = 1, Ok = 2 };
// The known notice this box is, when its buttons take the answer (No needs Yes/No; OK or Yes takes either), else null.
const Notice* KnownNotice(const std::string& id, unsigned buttons);
// The menu pad words of the answer: Confirm 0x40, Back 0x80 (NOTICES.md 2).
constexpr uint32_t kConfirmButton = 0x40, kBackButton = 0x80;
constexpr uint32_t PressFor(Answer a) { return a == Answer::Confirm ? kConfirmButton : kBackButton; }

// The box as the pad update finds it: still opening (or another one in front), idle and reading the pads, or gone.
enum class Box { Opening, Idle, Gone };
class NoticeAnswer {
public:
	static constexpr int kIdleFrames = 20, kRetryFrames = 90, kMaxPresses = 3;
	// DialogOpen opened a known notice with this handle (it takes over from one still waiting).
	void Opened(const Notice& notice, uint32_t handle);
	bool Waiting() const { return waiting_; }
	uint32_t Handle() const { return handle_; }
	const Notice* Current() const { return notice_; }
	// One pad update: the buttons to press on this frame, 0 for none.
	uint32_t Frame(Box box);
	int Presses() const { return presses_; }

private:
	const Notice* notice_ = nullptr;
	bool waiting_ = false;
	uint32_t handle_ = 0;
	int idle_ = 0, presses_ = 0;
};
// Start in the menu pad words (held, pressed, repeat); the title's StartOrConfirmAnyPad tests 0x4040.
constexpr uint32_t kStartButton = 0x4000;

// H3: titleWait's countdown (Community 0x9F80DB.., Steam 0x9FC83B..): `mov ecx,[eax]; test ecx,ecx; jle +8;
// dec ecx; mov [eax],ecx`, then the jmp to the epilogue. The jle (the site) becomes `jmp +3`, onto that jmp: the
// counter never runs out, so no PreloadDemoBattle and no DemoBattle.
constexpr size_t kCountdownLead = 4; // the site's offset in the checked window
constexpr uint8_t kCountdownStock[9] = {0x8B, 0x08, 0x85, 0xC9, 0x7E, 0x08, 0x49, 0x89, 0x08};
constexpr uint8_t kCountdownFrozen[2] = {0xEB, 0x03};
enum class Countdown { Frozen, AlreadyFrozen, Unknown, PatchFailed };
// site = the jle. Reads the window (site - kCountdownLead, 9 bytes) and writes the two bytes on a read-execute page.
Countdown FreezeCountdown(uint8_t* site);

// sfxt.env text with key set to value: the key's line replaced (the last one wins, as the launcher reads them), or
// appended. Other lines, comments and line ends are kept.
std::string SetEnvValue(const std::string& text, const std::string& key, const std::string& value);

} // namespace sfxt::fastboot
