// The player's visit to the Customize mode (src/ember/SfxtCustomizeFlow) against a made-up game that answers each
// request the way the game's Customize mode does with Ember's flow redirect (CustomizeEditor.hxx): an entry takes two
// frames to leave the main menu, the mode opens straight into the editor on the visit's fighter some frames later, on
// costume 1, slot 1, and the editor's Back (the player's or Ember's) leaves the mode, the main menu taking input some
// frames after. The way in and out, the player's own Back, F10 right after a page, the game going elsewhere, the
// refusals.

#include "ember/SfxtCustomizeFlow.hxx"

#include <cstdio>
#include <optional>
#include <string>

#include "test_support.hxx"

using namespace sfxte::costumes;

namespace {

constexpr int kEditorLoad = 60; // frames from the mode's start to the editor's first frame
constexpr int kMenuLoad = 30;   // frames from the editor's Back to the main menu taking input (Place::MenuLoading)

class FakeGame {
public:
	Place place = Place::MainMenu;
	bool editor = false;
	std::string fighter = "RYU"; // the fighter the visit asked for (CustomizeEditor's ChooseFighter)
	int costume = -1, slot = -1;
	int entries = 0, backs = 0, pages = 0;
	int offeredCostumes = 2; // the editor's own costume page offers Original and Swap (Alternate is the DLC menu gate's)

	Seen See() const {
		Seen seen;
		seen.place = menuLoading_ > 0 ? Place::MenuLoading : place;
		seen.editorOpen = editor;
		seen.fighter = editor ? fighter : std::string();
		seen.costume = editor ? costume : -1;
		seen.slot = editor ? slot : -1;
		return seen;
	}
	// The game's answer to what Ember asked, by the next frame.
	void Answer(const Ask& ask) {
		if (loading_ > 0 && --loading_ == 0) {
			editor = true;
			costume = 0;
			slot = 0;
		}
		if (menuLoading_ > 0) --menuLoading_;
		if (entering_ && --entering_ == 0) {
			place = Place::Customizing;
			loading_ = kEditorLoad;
		}
		if (ask.enter && place == Place::MainMenu && menuLoading_ == 0) {
			++entries;
			place = Place::Entering;
			entering_ = 2;
		}
		if (ask.press == EditorJourney::kNextCostume && editor) {
			++pages;
			costume = (costume + 1) % offeredCostumes;
		}
		if (ask.press == EditorJourney::kNextSlot && editor) {
			++pages;
			slot = (slot + 1) % 3;
		}
		if (ask.press == EditorJourney::kBack) {
			++backs;
			if (editor) Back();
		}
	}
	// The editor's Back: the game saves, the editor closes and the mode ends.
	void Back() {
		editor = false;
		place = Place::MainMenu;
		menuLoading_ = kMenuLoad;
	}

private:
	int menuLoading_ = 0; // the main menu built and not yet taking input
	int entering_ = 0;
	int loading_ = 0;
};

// Steps the journey until the player has the editor (at most `frames`).
void Open(EditorJourney& journey, FakeGame& game, int frames = 2000) {
	for (int frame = 0; journey.Now() != EditorJourney::Stage::Editing && frame < frames; ++frame) {
		Ask ask;
		CHECK(!journey.Step(game.See(), 0, ask));
		game.Answer(ask);
	}
	CHECK(journey.Now() == EditorJourney::Stage::Editing);
}

// Steps the journey until it ends; the result.
std::optional<EditResult> Finish(EditorJourney& journey, FakeGame& game, std::uint32_t commits, int frames = 2000) {
	std::optional<EditResult> result;
	for (int frame = 0; !result && frame < frames; ++frame) {
		Ask ask;
		result = journey.Step(game.See(), commits, ask);
		game.Answer(ask);
	}
	CHECK(result.has_value());
	return result;
}

void AVisitOpensTheEditorLeavesTheGameToThePlayerAndComesBack() {
	FakeGame game;
	game.fighter = "CNL";
	EditorJourney journey;
	CHECK(!journey.Start({"CNL", 1, 2}, Place::MainMenu, SeatState::Free, 7));
	CHECK(journey.Start({"CNL", 0, 0}, Place::MainMenu, SeatState::Free, 7) == EditRefusal::Busy);
	Open(journey, game);
	CHECK(game.costume == 1 && game.slot == 2);
	CHECK_EQ(game.entries, 1);
	CHECK_EQ(game.pages, 3); // the editor's own pages: its windows say what it shows
	CHECK_EQ(game.backs, 0); // straight into the editor: no select to walk
	// The player edits: they change the costume and slot in the editor themselves; Ember asks nothing meanwhile.
	game.costume = 0;
	game.slot = 1;
	for (int i = 0; i < 400; ++i) {
		Ask ask;
		CHECK(!journey.Step(game.See(), 7, ask));
		CHECK(!ask.press && !ask.enter);
	}
	// They leave the editor with its Back: the game saves and the mode ends; Ember presses nothing.
	game.Back();
	const std::optional<EditResult> result = Finish(journey, game, 8);
	CHECK(result && result->saved && result->asked.fighter == "CNL");
	CHECK(result->editedCostume == 0 && result->editedSlot == 1);
	CHECK(game.place == Place::MainMenu);
	CHECK_EQ(game.backs, 0);
	CHECK(!journey.Active());
}

// F10 right after the editor turned a page: Ember's Back goes at once, and the visit ends at a main menu that takes
// input, not while it loads (the shell is back only then, as a fresh arrival at the main menu).
void F10LeavesAtOnceAndEndsAtAMainMenuThatTakesInput() {
	FakeGame game;
	EditorJourney journey;
	CHECK(!journey.Start({"RYU", 1, 0}, Place::MainMenu, SeatState::Free, 0));
	Open(journey, game);
	journey.Leave();
	Ask ask;
	CHECK(!journey.Step(game.See(), 0, ask));
	CHECK_EQ(ask.press, EditorJourney::kBack);
	game.Answer(ask);
	bool loadingSeen = false;
	std::optional<EditResult> result;
	for (int frame = 0; frame < 2000 && !result; ++frame) {
		Ask next;
		const Seen seen = game.See();
		loadingSeen = loadingSeen || seen.place == Place::MenuLoading;
		result = journey.Step(seen, 0, next);
		CHECK(!result || seen.place == Place::MainMenu);
		game.Answer(next);
	}
	CHECK(loadingSeen);
	CHECK(result && !result->saved && !journey.Active());
	CHECK_EQ(game.backs, 1);
}

void AVisitIsRefusedWhileReadyOrAMatchStartsOrAwayFromTheMainMenu() {
	EditorJourney journey;
	CHECK(journey.Start({"RYU", 0, 0}, Place::MainMenu, SeatState::Ready, 0) == EditRefusal::Ready);
	CHECK(journey.Start({"RYU", 0, 0}, Place::MainMenu, SeatState::MatchStarting, 0) == EditRefusal::MatchStarting);
	for (const Place place : {Place::MenuLoading, Place::Entering, Place::Customizing, Place::Elsewhere})
		CHECK(journey.Start({"RYU", 0, 0}, place, SeatState::Free, 0) == EditRefusal::NotAtMainMenu);
	CHECK(!journey.Active());
}

// A costume the editor's own pages do not offer (Alternate behind the menus' DLC gate): the visit gives up on it after
// a round of pages and opens the slot on the costume the editor shows.
void AVisitToACostumeTheEditorDoesNotOfferStaysOnItsOwn() {
	FakeGame game;
	game.fighter = "KEN";
	EditorJourney journey;
	CHECK(!journey.Start({"KEN", 2, 1}, Place::MainMenu, SeatState::Free, 0));
	Open(journey, game, 4000);
	CHECK(game.slot == 1);
	CHECK_EQ(game.pages, EditorJourney::kCostumePresses + 1);
}

// A mode that never opens the editor: the visit gives up and backs out of it.
void AVisitThatCannotReachTheEditorGivesUp() {
	FakeGame game;
	EditorJourney journey;
	CHECK(!journey.Start({"RYU", 0, 0}, Place::MainMenu, SeatState::Free, 0));
	game.place = Place::Customizing; // the game's select, say
	std::optional<EditResult> result;
	int frame = 0;
	for (; !result && frame < 4 * EditorJourney::kOpenTimeoutFrames; ++frame) {
		Ask ask;
		result = journey.Step(game.See(), 0, ask);
		if (ask.press == EditorJourney::kBack) game.place = Place::MainMenu;
	}
	CHECK(result && !result->saved);
	CHECK(frame > EditorJourney::kOpenTimeoutFrames);
}

// The game goes elsewhere mid-visit: the visit ends there, nothing pressed. An editor on another fighter is not the
// visit's: Ember backs out of it and the mode.
void AVisitEndsWhereverTheGameGoes() {
	{
		FakeGame game;
		EditorJourney journey;
		CHECK(!journey.Start({"RYU", 0, 0}, Place::MainMenu, SeatState::Free, 0));
		Open(journey, game);
		game.editor = false;
		game.place = Place::Elsewhere;
		const std::optional<EditResult> result = Finish(journey, game, 0, 5);
		CHECK(result && !journey.Active());
		CHECK_EQ(game.backs, 0);
	}
	{
		FakeGame game;
		game.fighter = "KEN"; // not the visit's
		EditorJourney journey;
		CHECK(!journey.Start({"RYU", 0, 0}, Place::MainMenu, SeatState::Free, 0));
		const std::optional<EditResult> result = Finish(journey, game, 0);
		CHECK(result && game.place == Place::MainMenu);
		CHECK_EQ(game.pages, 0);
		CHECK_EQ(game.backs, 1); // out of that editor and the mode
	}
}

// Backs out of the mode are spaced (an editor sub-window closes on one; the next goes to the editor): one every
// kPressEvery frames, the first at once.
void BacksOutOfTheModeAreSpaced() {
	EditorJourney journey;
	CHECK(!journey.Start({"RYU", 0, 0}, Place::MainMenu, SeatState::Free, 0));
	journey.Leave();
	Seen select;
	select.place = Place::Customizing;
	for (int frame = 0; frame < EditorJourney::kPressEvery * 3; ++frame) {
		Ask ask;
		CHECK(!journey.Step(select, 0, ask));
		CHECK_EQ(ask.press, frame % EditorJourney::kPressEvery == 0 ? EditorJourney::kBack : 0u);
		CHECK(!ask.enter);
	}
}

// A visit whose mode fell back to the main menu's loading, or that finds the game elsewhere, gives up asking nothing:
// elsewhere at once, the loading once the main menu takes input.
void AVisitThatLosesItsModeGivesUpAskingNothing() {
	for (const Place place : {Place::MenuLoading, Place::Elsewhere}) {
		EditorJourney journey;
		CHECK(!journey.Start({"RYU", 0, 0}, Place::MainMenu, SeatState::Free, 0));
		Seen seen;
		seen.place = place;
		std::optional<EditResult> result;
		for (int frame = 0; frame < 3 && !result; ++frame) {
			Ask ask;
			result = journey.Step(seen, 0, ask);
			CHECK(!ask.press && !ask.enter);
		}
		if (place == Place::MenuLoading) {
			CHECK(!result && journey.Now() == EditorJourney::Stage::Returning);
			seen.place = Place::MainMenu;
			Ask ask;
			result = journey.Step(seen, 0, ask);
			CHECK(!ask.press && !ask.enter);
		}
		CHECK(result.has_value() && !result->saved && !journey.Active());
	}
}

} // namespace

int main() {
	AVisitOpensTheEditorLeavesTheGameToThePlayerAndComesBack();
	F10LeavesAtOnceAndEndsAtAMainMenuThatTakesInput();
	AVisitIsRefusedWhileReadyOrAMatchStartsOrAwayFromTheMainMenu();
	AVisitToACostumeTheEditorDoesNotOfferStaysOnItsOwn();
	AVisitThatCannotReachTheEditorGivesUp();
	AVisitEndsWhereverTheGameGoes();
	BacksOutOfTheModeAreSpaced();
	AVisitThatLosesItsModeGivesUpAskingNothing();
	std::puts("costume_flow_test: ok");
	return 0;
}
