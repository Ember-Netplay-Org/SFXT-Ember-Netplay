// The game's notices on the way to the main menu (MenuNotices.hxx, UNLOCK): which ids are answered and with what
// button, the buttons a type has, the answerer's one press per idle box, its retries and its giving up, and the
// instance Documents rules (Documents.hxx).
#include <cstdint>
#include <string>
#include <vector>

#include "Documents.hxx"
#include "MenuNotices.hxx"
#include "test_support.hxx"

using namespace sfxt::notices;

namespace {

// Types as the game passes them (NOTICES.md).
constexpr uint32_t kOk = 0x1202, kTutorialQuestion = 0x81201, kDlcOk = 0x102, kCreateSave = 0x101, kChecking = 0x1400;

bool HasNote(const std::vector<std::string>& notes, const std::string& part) {
	for (const std::string& n : notes)
		if (n.find(part) != std::string::npos) return true;
	return false;
}

void Buttons_() {
	CHECK(ButtonsOf(kOk) == Buttons::Ok);
	CHECK(ButtonsOf(kTutorialQuestion) == Buttons::YesNo);
	CHECK(ButtonsOf(kDlcOk) == Buttons::Ok);
	CHECK(ButtonsOf(kCreateSave) == Buttons::YesNo);
	CHECK(ButtonsOf(kChecking) == Buttons::None);
	CHECK(ButtonsOf(0x1207) == Buttons::Other);
}

void Rules() {
	// The 2-PC M1 run's notice, and every unlock.
	CHECK(RuleFor("ID_DLG_UNL_0011", kOk).answer == Answer::Confirm);
	CHECK(RuleFor("ID_DLG_UNL_0001", kOk).answer == Answer::Confirm);
	CHECK(RuleFor("ID_DLG_UNL_0018", kOk).answer == Answer::Confirm);
	CHECK(RuleFor("ID_TU1_DLG_0000", kOk).answer == Answer::Confirm);
	CHECK(RuleFor("ID_TU1_DLG_0002", kOk).answer == Answer::Confirm);
	CHECK(RuleFor("ID_DLG_GAM_0101", kOk).answer == Answer::Confirm);
	// The tutorial question is declined: Yes would leave for the tutorial.
	CHECK(RuleFor("ID_DLG_GAM_0100", kTutorialQuestion).answer == Answer::Decline);
	// A Decline needs a Yes/No box; with only OK it is the player's.
	CHECK(RuleFor("ID_DLG_GAM_0100", kOk).answer == Answer::Player);
	CHECK(RuleFor("ID_DLG_SRG_0102", kCreateSave).answer == Answer::Confirm);
	CHECK(RuleFor("ID_DLG_DLC_0001", kDlcOk).answer == Answer::Confirm);
	CHECK(RuleFor("ID_DLG_DLC_0004", kDlcOk).answer == Answer::Confirm);
	CHECK(RuleFor("ID_DLG_DLC_0100", kDlcOk).answer == Answer::Confirm);
	// No buttons: it closes by itself, whatever its id.
	CHECK(RuleFor("ID_DLG_DLC_0000", kChecking).answer == Answer::Wait);
	CHECK(RuleFor("ID_DLG_UNL_0011", kChecking).answer == Answer::Wait);
	CHECK(RuleFor("ID_DLG_NET_0300", 0x400).answer == Answer::Wait);
	CHECK(RuleFor("ID_DLG_SRG_0311", kOk).answer == Answer::Wait);
	// Anything else waits for the player: the benchmark question, the DLC Yes/No ones, a prefix that only looks alike.
	CHECK(RuleFor("ID_DLG_WARNBENCH", kCreateSave).answer == Answer::Player);
	CHECK(RuleFor("ID_DLG_DLC_0002", kCreateSave).answer == Answer::Player);
	CHECK(RuleFor("ID_DLG_UN", kOk).answer == Answer::Player);
	CHECK(RuleFor("ID_DLG_UNL_0011", 0x1207).answer == Answer::Player);
	CHECK(RuleFor("", kOk).answer == Answer::Player);
	CHECK_EQ(PressFor(Answer::Confirm), sfxt::menupad::kConfirm);
	CHECK_EQ(PressFor(Answer::Decline), sfxt::menupad::kBack);
	CHECK_EQ(PressFor(Answer::Wait), 0u);
	CHECK_EQ(PressFor(Answer::Player), 0u);
}

// The answerer: nothing until its box is the one shown and idle, then one press; again after kRetryFrames while it
// stays up, at most kPresses in all.
void AnswersOncePerIdleBox() {
	Answerer a;
	CHECK_EQ(a.Frame({true, true, 7}), 0u); // nothing opened through the hook yet
	a.Opened("ID_DLG_UNL_0011", kOk, 7);
	CHECK_EQ(a.Frame({true, false, 0}), 0u);  // asked, the box not built yet
	CHECK_EQ(a.Frame({true, false, 7}), 0u);  // sliding in
	CHECK_EQ(a.Frame({true, true, 6}), 0u);   // an older box still shown
	// Idle: the press once the box has been idle kSettleFrames frames.
	for (int i = 1; i < Answerer::kSettleFrames; ++i) CHECK_EQ(a.Frame({true, true, 7}), 0u);
	CHECK_EQ(a.Frame({true, true, 7}), sfxt::menupad::kConfirm);
	CHECK(HasNote(a.TakeNotes(), "notice: ID_DLG_UNL_0011 (unlocked, type 0x1202): OK"));
	CHECK_EQ(a.Frame({true, false, 7}), 0u); // closing
	CHECK_EQ(a.Frame({false, false, 7}), 0u);
	CHECK_EQ(a.TakeSeen(), std::string("ID_DLG_UNL_0011"));
	CHECK_EQ(a.TakeSeen(), std::string("none"));
}

void RetriesThenLeavesIt() {
	Answerer a;
	a.Opened("ID_DLG_GAM_0100", kTutorialQuestion, 3);
	int presses = 0, frames = 0;
	for (; frames < Answerer::kRetryFrames * (Answerer::kPresses + 2); ++frames)
		if (uint32_t p = a.Frame({true, true, 3})) {
			CHECK_EQ(p, sfxt::menupad::kBack);
			++presses;
		}
	CHECK_EQ(presses, Answerer::kPresses);
	const std::vector<std::string> notes = a.TakeNotes();
	CHECK(HasNote(notes, "Start Tutorial mode? (No)"));
	CHECK(HasNote(notes, "still up after 3 presses: left to the player"));
	// The next notice starts afresh.
	a.Opened("ID_DLG_GAM_0101", kOk, 4);
	uint32_t next = 0;
	for (int i = 0; i < Answerer::kSettleFrames && !next; ++i) next = a.Frame({true, true, 4});
	CHECK_EQ(next, sfxt::menupad::kConfirm);
	CHECK_EQ(a.TakeSeen(), std::string("ID_DLG_GAM_0100, ID_DLG_GAM_0101"));
}

void LeavesThePlayersOnes() {
	Answerer a;
	a.Opened("ID_DLG_WARNBENCH", kCreateSave, 9);
	for (int i = 0; i < 500; ++i) CHECK_EQ(a.Frame({true, true, 9}), 0u);
	const std::vector<std::string> notes = a.TakeNotes();
	CHECK_EQ(notes.size(), size_t{1});
	CHECK(HasNote(notes, "left to the player"));
	a.Opened("ID_DLG_DLC_0000", kChecking, 10);
	for (int i = 0; i < 500; ++i) CHECK_EQ(a.Frame({true, true, 10}), 0u);
	CHECK(HasNote(a.TakeNotes(), "closes by itself"));
}

void Documents() {
	using namespace sfxt::documents;
	CHECK(Redirects("instance"));
	CHECK(!Redirects(nullptr));
	CHECK(!Redirects(""));
	CHECK(!Redirects("player"));
	CHECK(!Redirects("instance "));
	CHECK(IsPersonal(0x05));
	CHECK(IsPersonal(0x05 | 0x8000)); // CSIDL_FLAG_CREATE
	CHECK(!IsPersonal(0x24));         // CSIDL_WINDOWS: RX3 saw it asked, and it passes through
	CHECK(!IsPersonal(0x8023));       // CSIDL_COMMON_APPDATA | CSIDL_FLAG_CREATE
	CHECK(!IsPersonal(0x0015));       // CSIDL_TEMPLATES: the low byte decides, not a bit of it
	CHECK(Root(L"C:\\d") == std::wstring(L"C:\\d\\documents"));
	CHECK(Root(L"").empty());
}

} // namespace

int main() {
	Buttons_();
	Rules();
	AnswersOncePerIdleBox();
	RetriesThenLeavesIt();
	LeavesThePlayersOnes();
	Documents();
	std::puts("SfxtMenuNotices: ok");
	return 0;
}
