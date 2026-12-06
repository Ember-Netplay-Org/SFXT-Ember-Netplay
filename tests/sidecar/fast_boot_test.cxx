// Fast boot's rules (FastBoot.hxx, docs/design/online/FAST_BOOT.md): SFXT_FAST_BOOT, the AutoSave row swap, the end
// of the boot, the title press and its re-arms, the pad it goes on and when it may pick it, the countdown patch on a
// read-execute page (the game's .text) and the launcher's sfxt.env setting.
#include <windows.h>

#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "FastBoot.hxx"
#include "test_support.hxx"

using namespace sfxt::fastboot;

namespace {

void Setting() {
	CHECK(Enabled(nullptr)); // the player's default
	CHECK(Enabled(""));
	CHECK(Enabled("1"));
	CHECK(Enabled("yes"));
	CHECK(!Enabled("0"));
}

void Rows() {
	CHECK(SkipsIntro("AutoSave", "Transit", "Next"));
	CHECK(!SkipsIntro("AutoSave", "Launch", "Next"));
	CHECK(!SkipsIntro("LogoCapcom", "Transit", "Next"));
	CHECK(!SkipsIntro("AutoSave", "Transit", "Cancel"));
	CHECK(!SkipsIntro(nullptr, "Transit", "Next"));
	// The swap is the game's own Opening row (Opening,Transit,Next,Title,FadeOut_Black_1,FadeIn_Black_30).
	CHECK_EQ(std::string(kIntroSkip.state), std::string("Opening"));
	CHECK_EQ(std::string(kIntroSkip.kind), std::string("Transit"));
	CHECK_EQ(std::string(kIntroSkip.message), std::string("Next"));

	CHECK(LeavesAdvertise("Advertise", "Transit", "Next") == Leave::MainMenu);
	CHECK(LeavesAdvertise("Advertise", "Transit", "Invitation") == Leave::Invitation);
	CHECK(LeavesAdvertise("Advertise", "Launch", "Init") == Leave::No);
	CHECK(LeavesAdvertise("AdvertiseComeBack", "Launch", "Init") == Leave::No); // main menu Back: the title waits
	CHECK(LeavesAdvertise("Title", "Transit", "Next") == Leave::No);
}

void OnePress() {
	Press p;
	CHECK(p.Pending() && !p.Armed());
	p.AtTitle();
	CHECK(p.Armed());
	p.AtTitle(); // armed until the pad update takes it
	CHECK(p.Armed());
	p.Taken();
	CHECK(!p.Armed());
	CHECK_EQ(p.Presses(), 1);
	p.Taken(); // nothing armed: no count
	CHECK_EQ(p.Presses(), 1);
	p.Done();
	CHECK(!p.Pending());
	p.AtTitle(); // the title after main menu Back
	CHECK(!p.Armed());
}

void Rearms() {
	Press p;
	p.AtTitle();
	p.Taken();
	// The title still waits (the press was missed): the next one comes after kRearmFrames title frames.
	for (int i = 1; i < Press::kRearmFrames; ++i) {
		p.AtTitle();
		CHECK(!p.Armed());
	}
	p.AtTitle();
	CHECK(p.Armed());
	p.Taken();
	CHECK_EQ(p.Presses(), 2);
	// At most kMaxPresses in all.
	for (int frame = 0; frame < 1000; ++frame) {
		p.AtTitle();
		if (p.Armed()) p.Taken();
	}
	CHECK_EQ(p.Presses(), Press::kMaxPresses);
	CHECK(p.Pending()); // the boot is not over, only the presses
}

void DoneDisarms() {
	Press p;
	p.AtTitle();
	p.Done(); // fast boot off, or Advertise left before the pad update ran
	CHECK(!p.Armed());
	CHECK_EQ(p.Presses(), 0);
}

void Pads() {
	const int keyboardAndPad[4] = {0, 1, -1, -1}, padTwo[4] = {-1, -1, 3, -1}, none[4] = {-1, -1, -1, -1};
	CHECK_EQ(PickPad(keyboardAndPad), 0);
	CHECK_EQ(PickPad(padTwo), 2); // a gamepad alone on pad 2
	CHECK_EQ(PickPad(none), -1);
	CHECK_EQ(kStartButton & 0x4040u, 0x4000u); // StartOrConfirmAnyPad's mask takes it
}

// The game's notices on the way to Ember: the known ones answered (Yes to the save, No to the tutorial, OK to the rest)
// once their box is idle, again if it stays, never after it went; any other box, or one whose buttons do not take the
// answer, is the player's.
void Notices() {
	const Notice* save = KnownNotice("ID_DLG_SRG_0102", 0x101);
	CHECK(save && save->answer == Answer::Confirm);
	const Notice* tutorial = KnownNotice("ID_DLG_GAM_0100", 0x81201);
	CHECK(tutorial && PressFor(tutorial->answer) == kBackButton);
	CHECK(KnownNotice("ID_DLG_UNL_0011", 0x1202) && KnownNotice("ID_TU1_DLG_0000", 0x2));
	CHECK(!KnownNotice("ID_DLG_GAM_0100", 0x2));       // No needs Yes/No buttons
	CHECK(!KnownNotice("ID_DLG_SRG_0105", 0x0));       // closes by itself
	CHECK(!KnownNotice("ID_DLG_DLC_0002", 0x1));       // a DLC question: the player's
	CHECK(!KnownNotice("ID_DLG_WARNBENCH_0000", 0x1)); // the benchmark question: the player's
	CHECK(!KnownNotice("ID_DLG_UNL_0011", 0x0));       // no buttons to press

	NoticeAnswer a;
	CHECK(!a.Frame(Box::Idle)); // nothing opened
	a.Opened(*save, 7);
	CHECK(a.Waiting() && a.Handle() == 7u && a.Current() == save);
	for (int i = 0; i < 5; ++i) CHECK(!a.Frame(Box::Opening));
	for (int i = 1; i < NoticeAnswer::kIdleFrames; ++i) CHECK(!a.Frame(Box::Idle));
	CHECK_EQ(a.Frame(Box::Idle), kConfirmButton); // the first press, after the idle frames
	for (int i = 1; i < NoticeAnswer::kRetryFrames; ++i) CHECK(!a.Frame(Box::Idle));
	CHECK_EQ(a.Frame(Box::Idle), kConfirmButton); // still idle: once more
	CHECK(!a.Frame(Box::Gone)); // answered: the box went
	CHECK(!a.Waiting());
	for (int i = 0; i < 200; ++i) CHECK(!a.Frame(Box::Idle)); // nothing more, whatever comes next
	a.Opened(*tutorial, 9);
	int presses = 0;
	for (int i = 0; i < 1000; ++i)
		if (const uint32_t press = a.Frame(Box::Idle)) presses += press == kBackButton;
	CHECK_EQ(presses, NoticeAnswer::kMaxPresses); // a box that never closes is the player's after three
}
// The device list as the Community build logs it on this PC: four XInput slots, a DirectInput device, the keyboards.
void Devices() {
	const std::string list[8] = {".?AVPadDevice@QLOC@SFTK@XG@@",           ".?AVPadDevice@QLOC@SFTK@XG@@",
	                             ".?AVPadDevice@QLOC@SFTK@XG@@",           ".?AVPadDevice@QLOC@SFTK@XG@@",
	                             ".?AVDirectInputDevice@QLOC@SFTK@XG@@",   ".?AVDefaultKeyboardDevice@QLOC@SFTK@XG@@",
	                             ".?AVVirtualKeyboardDeviceB@QLOC@SFTK@XG@@", ".?AVVirtualKeyboardDeviceA@QLOC@SFTK@XG@@"};
	auto devices = [&](const bool (&connected)[8]) {
		std::vector<Device> out;
		for (int i = 0; i < 8; ++i) out.push_back({list[i], connected[i]});
		return out;
	};
	const bool keyboardsOnly[8] = {false, false, false, false, false, true, true, true};
	CHECK_EQ(PickDevice(devices(keyboardsOnly)), 5); // empty XInput slots are not picked (empty slot 0 got the Start)
	const bool padTwo[8] = {false, false, true, false, false, true, true, true};
	CHECK_EQ(PickDevice(devices(padTwo)), 2); // a connected gamepad wins over the keyboards
	const bool stick[8] = {false, false, false, false, true, true, true, true};
	CHECK_EQ(PickDevice(devices(stick)), 4);
	const bool none[8] = {};
	CHECK_EQ(PickDevice(devices(none)), -1);
	CHECK_EQ(PickDevice({}), -1);
	// The XInput slot the player pressed last wins over an earlier connected pad, unless it has gone.
	const bool padsOneThree[8] = {false, true, false, true, false, true, true, true};
	std::vector<Device> pressedThree = devices(padsOneThree);
	pressedThree[3].pressedLast = true;
	CHECK_EQ(PickDevice(pressedThree), 3);
	pressedThree[3].connected = false;
	CHECK_EQ(PickDevice(pressedThree), 1);
}

// The pick waits for the controller layer to settle, then, when it placed the pads, for every slot to be read again.
void Placed() {
	using Reads = std::array<uint64_t, 4>;
	PadsPlaced off;
	CHECK(!off.Update(false, false, Reads{}));          // still starting
	CHECK(off.Update(true, false, Reads{}));            // off or failed: nothing to wait for
	PadsPlaced placed;
	CHECK(!placed.Update(false, true, Reads{1, 1, 1, 1}));
	CHECK(!placed.Update(true, true, Reads{4, 1, 1, 1})); // the reads when it settled
	CHECK(!placed.Update(true, true, Reads{9, 2, 2, 1})); // slot 3 not read since
	CHECK(placed.Update(true, true, Reads{9, 2, 2, 2}));
}

// titleWait's countdown as Community 0x9F80DB.. has it, with the jmp to the epilogue after it.
constexpr uint8_t kStock[] = {0x8B, 0x08, 0x85, 0xC9, 0x7E, 0x08, 0x49, 0x89, 0x08, 0xE9, 0x99, 0x00, 0x00, 0x00};
constexpr uint8_t kFrozen[] = {0x8B, 0x08, 0x85, 0xC9, 0xEB, 0x03, 0x49, 0x89, 0x08, 0xE9, 0x99, 0x00, 0x00, 0x00};

class CodePage {
public:
	explicit CodePage(const uint8_t* bytes, size_t size) {
		page_ = static_cast<uint8_t*>(VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
		CHECK(page_ != nullptr);
		memcpy(page_, bytes, size);
		DWORD old;
		CHECK(VirtualProtect(page_, 4096, PAGE_EXECUTE_READ, &old));
	}
	~CodePage() { VirtualFree(page_, 0, MEM_RELEASE); }
	uint8_t* Site() { return page_ + kCountdownLead; }
	bool Equals(const uint8_t* bytes, size_t size) const { return !memcmp(page_, bytes, size); }
	DWORD Protection() const {
		MEMORY_BASIC_INFORMATION info{};
		VirtualQuery(page_, &info, sizeof info);
		return info.Protect;
	}

private:
	uint8_t* page_;
};

void Countdowns() {
	CHECK(!memcmp(kStock, kCountdownStock, sizeof kCountdownStock));
	{
		CodePage page(kStock, sizeof kStock);
		CHECK(FreezeCountdown(page.Site()) == Countdown::Frozen);
		CHECK(page.Equals(kFrozen, sizeof kFrozen));
		CHECK_EQ(page.Protection(), static_cast<DWORD>(PAGE_EXECUTE_READ)); // put back
		CHECK(FreezeCountdown(page.Site()) == Countdown::AlreadyFrozen);
		CHECK(page.Equals(kFrozen, sizeof kFrozen));
	}
	// The jmp +3 lands on the existing jmp to the epilogue: past dec/mov (3 bytes after the 2-byte jle).
	CHECK_EQ(static_cast<int>(kCountdownFrozen[1]), 3);
	// Another build's bytes are left alone.
	uint8_t other[sizeof kStock];
	memcpy(other, kStock, sizeof other);
	other[6] = 0x90;
	CodePage page(other, sizeof other);
	CHECK(FreezeCountdown(page.Site()) == Countdown::Unknown);
	CHECK(page.Equals(other, sizeof other));
}

void EnvFile() {
	CHECK_EQ(SetEnvValue("", "SFXT_FAST_BOOT", "0"), std::string("SFXT_FAST_BOOT=0\n"));
	CHECK_EQ(SetEnvValue("SFXT_NAME=Ryu\n", "SFXT_FAST_BOOT", "1"), std::string("SFXT_NAME=Ryu\nSFXT_FAST_BOOT=1\n"));
	CHECK_EQ(SetEnvValue("SFXT_NAME=Ryu", "SFXT_FAST_BOOT", "1"), std::string("SFXT_NAME=Ryu\nSFXT_FAST_BOOT=1\n"));
	// Replaced in place, CRLF kept; a later duplicate goes (the launcher's last line would win).
	CHECK_EQ(SetEnvValue("# mine\r\nSFXT_FAST_BOOT=1\r\nSFXT_NAME=Ryu\r\nSFXT_FAST_BOOT=1\r\n", "SFXT_FAST_BOOT", "0"),
	         std::string("# mine\r\nSFXT_FAST_BOOT=0\r\nSFXT_NAME=Ryu\r\n"));
	CHECK_EQ(SetEnvValue("SFXT_FAST_BOOT=1", "SFXT_FAST_BOOT", "0"), std::string("SFXT_FAST_BOOT=0"));
	// Comments, other keys with the same start and a new file with CRLF.
	CHECK_EQ(SetEnvValue("#SFXT_FAST_BOOT=1\nSFXT_FAST_BOOTX=2\n", "SFXT_FAST_BOOT", "0"),
	         std::string("#SFXT_FAST_BOOT=1\nSFXT_FAST_BOOTX=2\nSFXT_FAST_BOOT=0\n"));
	CHECK_EQ(SetEnvValue("A=1\r\n", "SFXT_FAST_BOOT", "1"), std::string("A=1\r\nSFXT_FAST_BOOT=1\r\n"));
}

// The fight's local menu pad entry (Match.cxx's TakeLocalFightDevice): the menu's last device takes entry 0 when the
// entry holds another one, and only then. The game's keyboards are all named so (FAST_BOOT_CHECK.md's device list).
void FightDevice() {
	CHECK(KeyboardClass(".?AVDefaultKeyboardDevice@QLOC@SFTK@XG@@"));
	CHECK(KeyboardClass(".?AVVirtualKeyboardDeviceA@QLOC@SFTK@XG@@"));
	CHECK(KeyboardClass(".?AVVirtualKeyboardDeviceB@QLOC@SFTK@XG@@"));
	CHECK(!KeyboardClass(".?AVPadDevice@QLOC@SFTK@XG@@"));
	CHECK(!KeyboardClass(".?AVDirectInputDevice@QLOC@SFTK@XG@@"));
	CHECK(!KeyboardClass(nullptr));

	CHECK_EQ(LocalFightDevice(6, 0), 6);   // the menu's keyboard takes the pad's entry
	CHECK_EQ(LocalFightDevice(0, 6), 0);   // the menu's pad takes the entry back
	CHECK_EQ(LocalFightDevice(6, 6), -1);  // the entry holds the menu's device already
	CHECK_EQ(LocalFightDevice(-1, 0), -1); // no device to give it
}

} // namespace

int main() {
	Setting();
	Rows();
	OnePress();
	Rearms();
	DoneDisarms();
	Pads();
	Devices();
	Placed();
	Notices();
	Countdowns();
	EnvFile();
	FightDevice();
	std::puts("fast boot: ok");
	return 0;
}
