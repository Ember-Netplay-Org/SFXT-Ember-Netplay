// The Customize mode driven from Ember (src/ember/SfxtCustomizeFlow, SfxtCostumePass) against a made-up game that
// answers each request the way the game's Customize mode does: an entry takes a frame to leave the main menu, the select
// hands the editor the chosen fighter on a confirm and the editor opens some frames later on costume 1, slot 1, Back
// leaves the editor for the select and the select for the main menu. The driver's way in and out, the player's visit
// (with the room's refusals), the pass's pictures, its stepping aside and going on, a picture asked for again, and the
// cache's stamp.

#include "ember/SfxtCostumePass.hxx"
#include "ember/SfxtCustomizeFlow.hxx"
#include "ember/SfxtLookCache.hxx"
#include "preview/LookFit.hxx"

#include <cstdio>
#include <string>
#include <vector>

#include "test_support.hxx"

using namespace sfxte::costumes;

namespace {

constexpr int kEditorLoad = 18; // frames from the select's confirm to the editor's first frame
constexpr int kMenuLoad = 30;   // frames from the select's Back to the main menu taking input (Place::MenuLoading)

class FakeGame {
public:
	Place place = Place::MainMenu;
	bool editor = false;
	std::string fighter;
	int costume = -1, slot = -1;
	std::uint32_t handedOver = 0;
	std::string chosen;     // what the select hands over
	int entries = 0, confirms = 0, backs = 0, shows = 0, pages = 0;
	int offeredCostumes = 2; // the editor's own costume page offers Original and Swap (Alternate is the DLC menu gate's)
	bool frozen = false;    // the player's game: nothing moves on its own

	Seen See() const {
		Seen seen;
		seen.place = menuLoading_ > 0 ? Place::MenuLoading : place;
		seen.editorOpen = editor;
		seen.fighter = editor ? fighter : std::string();
		seen.costume = editor ? costume : -1;
		seen.slot = editor ? slot : -1;
		seen.handedOver = handedOver;
		return seen;
	}
	// The game's answer to what Ember asked, by the next frame.
	void Answer(const Ask& ask) {
		if (loading_ > 0 && --loading_ == 0) {
			editor = true;
			fighter = loadingFighter_;
			costume = 0;
			slot = 0;
		}
		if (menuLoading_ > 0) --menuLoading_;
		if (entering_ && --entering_ == 0) place = Place::Customizing;
		if (ask.fighter) chosen = *ask.fighter;
		if (ask.enter && place == Place::MainMenu && menuLoading_ == 0) {
			++entries;
			place = Place::Entering;
			entering_ = 2;
		}
		if (ask.costume && ask.slot && editor) {
			++shows;
			costume = *ask.costume;
			slot = *ask.slot;
		}
		if (ask.press == CustomizeDriver::kConfirm) {
			++confirms;
			if (place == Place::Customizing && !editor && loading_ == 0 && !chosen.empty()) {
				++handedOver;
				loading_ = kEditorLoad;
				loadingFighter_ = chosen;
			}
		}
		if (ask.press == CustomizeDriver::kNextCostume && editor) {
			++pages;
			costume = (costume + 1) % offeredCostumes;
		}
		if (ask.press == CustomizeDriver::kNextSlot && editor) {
			++pages;
			slot = (slot + 1) % 3;
		}
		if (ask.press == CustomizeDriver::kBack) {
			++backs;
			if (editor) editor = false;
			else if (place == Place::Customizing && loading_ == 0) {
				place = Place::MainMenu;
				menuLoading_ = kMenuLoad;
			}
		}
	}

private:
	int menuLoading_ = 0; // the main menu built and not yet taking input
	int entering_ = 0;
	int loading_ = 0;
	std::string loadingFighter_;
};

// Steps the driver until it reports `want` (at most `frames`); the frames it took.
int Drive(CustomizeDriver& driver, FakeGame& game, Progress want, int frames = 2000) {
	for (int frame = 0; frame < frames; ++frame) {
		Ask ask;
		const Progress progress = driver.Step(game.See(), ask);
		game.Answer(ask); // what a frame asks is carried out, the one that arrives included
		if (progress == want) return frame;
	}
	CHECK(false);
	return -1;
}

void TheDriverTakesTheGameIntoTheEditorAndBackOut() {
	FakeGame game;
	CustomizeDriver driver(CustomizeDriver::Showing::ByCall);
	driver.Want({"KEN", 2, 1});
	Drive(driver, game, Progress::Reached);
	CHECK(game.editor && game.fighter == "KEN" && game.costume == 2 && game.slot == 1);
	CHECK_EQ(game.entries, 1);
	CHECK_EQ(game.confirms, 1); // one confirm: the editor's load is waited for
	CHECK_EQ(game.shows, 1);
	CHECK_EQ(game.chosen, std::string("KEN"));
	// Another costume of the same fighter: no way out, only a request.
	driver.Want({"KEN", 0, 0});
	Drive(driver, game, Progress::Reached);
	CHECK_EQ(game.backs, 0);
	// Another fighter: back to the select, the select's confirm opens them.
	driver.Want({"RYU", 1, 0});
	Drive(driver, game, Progress::Reached);
	CHECK(game.fighter == "RYU" && game.costume == 1);
	CHECK_EQ(game.backs, 1);
	CHECK_EQ(game.entries, 1);
	// Out: the editor, then the select, with the game's Back; at the main menu the select hands over nobody.
	driver.WantMainMenu();
	Drive(driver, game, Progress::Reached);
	CHECK(game.place == Place::MainMenu);
	CHECK_EQ(game.backs, 3);
	CHECK(game.chosen.empty());
}

void PressesAreSpacedAndNothingIsAskedElsewhere() {
	FakeGame game;
	game.place = Place::Customizing; // the select, which ignores confirms for now (nobody to hand over yet)
	CustomizeDriver driver(CustomizeDriver::Showing::ByCall);
	driver.WantMainMenu();
	int presses = 0;
	for (int frame = 0; frame < CustomizeDriver::kPressEvery * 3; ++frame) {
		Ask ask;
		driver.Step(game.See(), ask);
		presses += ask.press != 0;
	}
	CHECK_EQ(presses, 3);
	// A main menu that does not take input yet is not one to enter from: nothing is held or asked there.
	game.place = Place::MainMenu;
	{
		CustomizeDriver into(CustomizeDriver::Showing::ByCall);
		into.Want({"RYU", 0, 0});
		Seen loading = game.See();
		loading.place = Place::MenuLoading;
		Ask ask;
		CHECK(into.Step(loading, ask) == Progress::Blocked);
		CHECK(!ask.press && !ask.enter);
	}
	game.place = Place::Elsewhere; // a battle
	Ask ask;
	CHECK(driver.Step(game.See(), ask) == Progress::Blocked);
	CHECK(!ask.press && !ask.enter && !ask.costume);
}

void AVisitOpensTheEditorLeavesTheGameToThePlayerAndComesBack() {
	FakeGame game;
	EditorJourney journey;
	CHECK(!journey.Start({"CNL", 1, 2}, Place::MainMenu, SeatState::Free, 7));
	CHECK(journey.Start({"CNL", 0, 0}, Place::MainMenu, SeatState::Free, 7) == EditRefusal::Busy);
	std::uint32_t commits = 7;
	int frame = 0;
	int handedOver = 0;
	for (; journey.Now() != EditorJourney::Stage::Editing && frame < 2000; ++frame) {
		Ask ask;
		CHECK(!journey.Step(game.See(), commits, ask));
		handedOver += ask.editorHandedOver;
		game.Answer(ask);
	}
	// Said once, on the step that gives the player the editor.
	CHECK_EQ(handedOver, 1);
	CHECK(game.fighter == "CNL" && game.costume == 1 && game.slot == 2);
	CHECK_EQ(game.shows, 0); // a visit's editor is brought there by its own pages: its windows say what it shows
	CHECK_EQ(game.pages, 3);
	// The player edits: they change the costume and slot in the editor themselves; Ember asks nothing meanwhile.
	game.costume = 0;
	game.slot = 1;
	for (int i = 0; i < 400; ++i) {
		Ask ask;
		CHECK(!journey.Step(game.See(), commits, ask));
		CHECK(!ask.press && !ask.costume && !ask.enter);
	}
	// They leave the editor with Back: the game saves.
	game.editor = false;
	++commits;
	std::optional<EditResult> result;
	for (frame = 0; !result && frame < 2000; ++frame) {
		Ask ask;
		result = journey.Step(game.See(), commits, ask);
		game.Answer(ask);
	}
	CHECK(result && result->saved && result->asked.fighter == "CNL");
	CHECK(result->editedCostume == 0 && result->editedSlot == 1);
	CHECK(game.place == Place::MainMenu);
	CHECK(!journey.Active());
}

void AVisitIsRefusedWhileReadyOrAMatchStartsAndF10LeavesIt() {
	EditorJourney journey;
	CHECK(journey.Start({"RYU", 0, 0}, Place::MainMenu, SeatState::Ready, 0) == EditRefusal::Ready);
	CHECK(journey.Start({"RYU", 0, 0}, Place::MainMenu, SeatState::MatchStarting, 0) == EditRefusal::MatchStarting);
	CHECK(journey.Start({"RYU", 0, 0}, Place::Elsewhere, SeatState::Free, 0) == EditRefusal::NotAtMainMenu);
	CHECK(!journey.Active());
	FakeGame game;
	CHECK(!journey.Start({"RYU", 0, 0}, Place::MainMenu, SeatState::Free, 0));
	for (int frame = 0; journey.Now() != EditorJourney::Stage::Editing && frame < 2000; ++frame) {
		Ask ask;
		journey.Step(game.See(), 0, ask);
		game.Answer(ask);
	}
	journey.Leave(); // F10
	std::optional<EditResult> result;
	for (int frame = 0; !result && frame < 2000; ++frame) {
		Ask ask;
		result = journey.Step(game.See(), 0, ask);
		game.Answer(ask);
	}
	CHECK(result && !result->saved);
	CHECK(game.place == Place::MainMenu);
}

// The pass has the mode under the shell (another fighter's editor open): a visit takes it over where it is, with no
// way back to the main menu first.
void AVisitTakesTheModeOverFromThePass() {
	FakeGame game;
	CostumePass pass({{"RYU", 0}, {"RYU", 1}});
	for (int frame = 0; frame < 2000 && !(game.editor && game.fighter == "RYU"); ++frame) {
		Ask ask;
		pass.Step(true, game.See(), ask);
		game.Answer(ask);
	}
	CHECK(pass.HoldsGame());
	const int entries = game.entries;
	EditorJourney journey;
	CHECK(!journey.Start({"KEN", 1, 0}, Place::Customizing, SeatState::Free, 0));
	for (int frame = 0; journey.Now() != EditorJourney::Stage::Editing && frame < 2000; ++frame) {
		Ask ask;
		journey.Step(game.See(), 0, ask);
		game.Answer(ask);
	}
	CHECK(game.fighter == "KEN" && game.costume == 1);
	CHECK_EQ(game.entries, entries);
}

// A costume the editor's own pages do not offer (Alternate behind the menus' DLC gate): the visit gives up on it after
// a round of pages and opens the slot on the costume the editor shows.
void AVisitToACostumeTheEditorDoesNotOfferStaysOnItsOwn() {
	FakeGame game;
	EditorJourney journey;
	CHECK(!journey.Start({"KEN", 2, 1}, Place::MainMenu, SeatState::Free, 0));
	for (int frame = 0; journey.Now() != EditorJourney::Stage::Editing && frame < 4000; ++frame) {
		Ask ask;
		journey.Step(game.See(), 0, ask);
		game.Answer(ask);
	}
	CHECK(journey.Now() == EditorJourney::Stage::Editing);
	CHECK(game.fighter == "KEN" && game.slot == 1);
	CHECK_EQ(game.pages, CustomizeDriver::kCostumePresses + 1);
}

void AVisitThatCannotReachTheEditorGivesUp() {
	FakeGame game;
	EditorJourney journey;
	CHECK(!journey.Start({"RYU", 0, 0}, Place::MainMenu, SeatState::Free, 0));
	game.place = Place::Customizing; // a select that never takes the confirm
	std::optional<EditResult> result;
	int frame = 0;
	for (; !result && frame < 4 * EditorJourney::kOpenTimeoutFrames; ++frame) {
		Ask ask;
		result = journey.Step(game.See(), 0, ask);
		if (ask.press == CustomizeDriver::kBack) game.place = Place::MainMenu;
	}
	CHECK(result && !result->saved);
	CHECK(frame > EditorJourney::kOpenTimeoutFrames);
}

// One pass run while it may: what it captured, in order.
std::vector<LookKey> RunPass(CostumePass& pass, FakeGame& game, int frames, bool mayRun = true, bool fail = false) {
	std::vector<LookKey> taken;
	for (int frame = 0; frame < frames && !pass.Finished(); ++frame) {
		Ask ask;
		const CostumePass::Frame step = pass.Step(mayRun, game.See(), ask);
		if (step.capture) {
			// The picture is taken from a frame the editor drew quietly, on the look asked for.
			CHECK(step.pictureMode);
			CHECK(game.editor && game.fighter == step.capture->fighter && game.costume == step.capture->costume);
			taken.push_back(*step.capture);
			pass.Captured(!fail);
		}
		game.Answer(ask);
	}
	return taken;
}

void ThePassTakesEveryLookAndLeavesTheModeWhenDone() {
	FakeGame game;
	CostumePass pass({{"RYU", 0}, {"RYU", 1}, {"RYU", 2}, {"MGM", 0}});
	const std::vector<LookKey> taken = RunPass(pass, game, 20000);
	CHECK(pass.Finished());
	CHECK(taken == (std::vector<LookKey>{{"RYU", 0}, {"RYU", 1}, {"RYU", 2}, {"MGM", 0}}));
	CHECK(game.place == Place::MainMenu);
	CHECK(!pass.HoldsGame());
	CHECK_EQ(game.entries, 1);
	CHECK(pass.GivenUp().empty());
}

void ThePassStepsAsideAndGoesOn() {
	FakeGame game;
	CostumePass pass({{"RYU", 0}, {"KEN", 0}, {"KEN", 1}});
	// It may not run: nothing is asked, the game stays at the main menu.
	CHECK(RunPass(pass, game, 300, false).empty());
	CHECK(!pass.HoldsGame());
	CHECK_EQ(game.entries, 0);
	// It runs until the first picture and a little more: it holds the game in the mode.
	std::vector<LookKey> taken;
	for (int frame = 0; frame < 20000 && taken.empty(); ++frame) {
		Ask ask;
		const CostumePass::Frame step = pass.Step(true, game.See(), ask);
		if (step.capture) {
			taken.push_back(*step.capture);
			pass.Captured(true);
		}
		game.Answer(ask);
	}
	RunPass(pass, game, 40);
	CHECK(pass.HoldsGame());
	// A match is wanted (or the player closed the shell): it steps aside, back to the main menu, and asks nothing more.
	// It holds the game the whole way, the main menu's loading included, and lets go only once the menu takes input:
	// a pass that let go while the menu loaded handed the shell a fresh arrival at the main menu, which opened the shell
	// again and let the pass take the game straight back into the mode.
	bool loadingSeen = false;
	for (int frame = 0; frame < 2000 && pass.HoldsGame(); ++frame) {
		Ask ask;
		const Seen seen = game.See();
		loadingSeen = loadingSeen || seen.place == Place::MenuLoading;
		pass.Step(false, seen, ask);
		CHECK(pass.HoldsGame() || seen.place == Place::MainMenu);
		game.Answer(ask);
	}
	CHECK(loadingSeen);
	CHECK(!pass.HoldsGame());
	CHECK(game.place == Place::MainMenu);
	CHECK_EQ(pass.Left(), 2u);
	// It may again: it goes on with what is left.
	const std::vector<LookKey> rest = RunPass(pass, game, 20000);
	CHECK(rest == (std::vector<LookKey>{{"KEN", 0}, {"KEN", 1}}));
	CHECK(pass.Finished());
	CHECK_EQ(game.entries, 2);
}

// A picture whose frames were left (the player's visit took the mode meanwhile) is asked for again once the look has
// settled anew, and nothing is asked while the pass waits for it.
void APictureLeftUnfinishedIsAskedForAgain() {
	FakeGame game;
	CostumePass pass({{"RYU", 0}});
	std::optional<LookKey> asked;
	for (int frame = 0; frame < 20000 && !asked; ++frame) {
		Ask ask;
		asked = pass.Step(true, game.See(), ask).capture;
		game.Answer(ask);
	}
	CHECK(asked && *asked == (LookKey{"RYU", 0}));
	for (int frame = 0; frame < 50; ++frame) {
		Ask ask;
		const CostumePass::Frame step = pass.Step(true, game.See(), ask);
		CHECK(step.pictureMode && !step.capture);
		game.Answer(ask);
	}
	pass.Retake();
	std::optional<LookKey> again;
	int frames = 0;
	for (; frames < 20000 && !again; ++frames) {
		Ask ask;
		again = pass.Step(true, game.See(), ask).capture;
		game.Answer(ask);
	}
	CHECK(again && *again == (LookKey{"RYU", 0}));
	CHECK(frames >= CostumePass::kSettleFrames);
	pass.Captured(true);
	CHECK_EQ(pass.Left(), 0u);
	CHECK(pass.GivenUp().empty());
}

void ALookThatCannotBeTakenIsGivenUp() {
	FakeGame game;
	CostumePass failing({{"RYU", 0}});
	RunPass(failing, game, 20000, true, true);
	CHECK(failing.Finished());
	CHECK(failing.GivenUp() == (std::vector<LookKey>{{"RYU", 0}}));
	// A fighter the select never hands over (the game lacks them): given up after the timeout, then the next.
	FakeGame stuck;
	CostumePass pass({{"ZZZ", 0}, {"RYU", 0}});
	std::vector<LookKey> taken;
	for (int frame = 0; frame < 20000 && !pass.Finished(); ++frame) {
		Ask ask;
		const CostumePass::Frame step = pass.Step(true, stuck.See(), ask);
		if (step.capture) {
			taken.push_back(*step.capture);
			pass.Captured(true);
		}
		// The select hands an unknown fighter nobody: it loads the editor of whoever the cursor is on.
		if (ask.fighter && *ask.fighter == "ZZZ") ask.fighter = std::string("ABL");
		stuck.Answer(ask);
	}
	CHECK(pass.GivenUp() == (std::vector<LookKey>{{"ZZZ", 0}}));
	CHECK(taken == (std::vector<LookKey>{{"RYU", 0}}));
}

void TheCacheIsKeyedByTheGameDataAndTheFormat() {
	CHECK_EQ(FileName({"RYU", 0}), std::string("RYU-1.png"));
	CHECK_EQ(FileName({"MGM", 0}), std::string("MGM-1.png"));
	CHECK_EQ(FileName({"KAZ", 2}), std::string("KAZ-3.png"));
	const CacheStamp stamp{"sfxt-data/0123abcd|sfxt-picks/89ef", 1};
	CHECK(ReadStamp(WriteStamp(stamp)) == stamp);
	CHECK(ReadStamp(WriteStamp(stamp)) != (CacheStamp{"sfxt-data/0123abcd|sfxt-picks/89ef", 2}));
	CHECK(ReadStamp(WriteStamp(stamp)) != (CacheStamp{"sfxt-data/ffff|sfxt-picks/89ef", 1}));
	CHECK(!ReadStamp(""));
	CHECK(!ReadStamp("only one line"));
	CHECK(!ReadStamp("data\nnot a number\n"));
	CHECK(!ReadStamp("\n1\n"));
	// The style is in the format: walled pictures and cut-outs never share a folder, and a folder of walled pictures
	// stays valid for LookStyle::Wall.
	CHECK_EQ(GrabFormat(sfxt::preview::LookStyle::Wall), 2);
	CHECK(GrabFormat(sfxt::preview::LookStyle::CutOut) != GrabFormat(sfxt::preview::LookStyle::Wall));
	// A new framing rule recrops every picture from its sources (crop.txt): the cut-outs' rule is version 5.
	CHECK_EQ(sfxt::preview::FitRule{}.version, 5);
}

} // namespace

int main() {
	TheDriverTakesTheGameIntoTheEditorAndBackOut();
	PressesAreSpacedAndNothingIsAskedElsewhere();
	AVisitOpensTheEditorLeavesTheGameToThePlayerAndComesBack();
	AVisitIsRefusedWhileReadyOrAMatchStartsAndF10LeavesIt();
	AVisitThatCannotReachTheEditorGivesUp();
	AVisitTakesTheModeOverFromThePass();
	AVisitToACostumeTheEditorDoesNotOfferStaysOnItsOwn();
	ThePassTakesEveryLookAndLeavesTheModeWhenDone();
	ThePassStepsAsideAndGoesOn();
	APictureLeftUnfinishedIsAskedForAgain();
	ALookThatCannotBeTakenIsGivenUp();
	TheCacheIsKeyedByTheGameDataAndTheFormat();
	std::puts("costume_flow_test: ok");
	return 0;
}
