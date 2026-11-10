#pragma once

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
// Fast boot gives menu pad 0 a device itself, the one the player most likely holds: the first connected one that is
// not a keyboard or a mouse (by RTTI class name), else the first connected one. connected is the device's own
// status (vf7 == 0; FAST_BOOT_CHECK.md): the four XInput slots are always listed, and an empty slot 0 got the
// title's Start and with it the active controller (FAST_BOOT.md §7 risk 1). -1 when none is connected.
struct Device {
	std::string className;
	bool connected;
};
int PickDevice(const std::vector<Device>& devices);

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
