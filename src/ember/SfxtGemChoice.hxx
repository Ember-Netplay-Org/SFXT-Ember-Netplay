#pragma once

// SFxT's Gems page in Ember's picker (docs/design/EMBER_GEMS.md, "What a player sees"): every set one of the team's two
// fighters may carry, as cards, and the one way into the editor (SfxtGemPages). Opened by Select on a fighter's Gems row
// on the team page, and by the room bar's Gems button (SelectionStart::Options) straight from the room.
//
//   tabs              one per fighter, the point's then the partner's (LB and RB): the page shows one fighter's cards.
//   cards             "+ New set" while an own set is free, each own set that is not empty ("My set 2 · Rushdown"),
//                     then No gems, the five tournament sets and Capcom's two presets where the fighter has them. The
//                     set the room match takes is marked. A set the table's rule does not take stays, dimmed, with why.
//   Copy sets from game save   under the cards, behind a confirmation.
//
// Select on a card equips it and goes back (to the room when the page was opened from it, else to the team page); on a
// card the rule refuses it says why. Y edits an own set, copies a tournament or Capcom set into the first free own set and
// edits the copy, or starts a new set. Leaving the editor (Back or Done) equips the set built where the table takes it,
// and says which tables play it where it does not.
//
// Pure (cards from the pick and the fighters' own sets, answers that move the pages and name what to store), for the
// tests; the screen stores what the answer hands back.

#include "ember/SfxtGemPages.hxx"
#include "ember/SfxtGemText.hxx"
#include "ember/SfxtGems.hxx"
#include "ember/SfxtPickPages.hxx"
#include "ember/SfxtPickStore.hxx"
#include "ember/SfxtSaveGems.hxx"

#include <array>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace sfxte::gemchoice {

using sf4e::ui::MenuAction;
using sf4e::ui::MenuEntry;
using sf4e::ui::MenuNavigation;

constexpr const char* kPage = "gem-choice";
constexpr const char* kCopyButton = "gem-copy";

// What a card offers: a set the fighter can carry, or a new own set to build.
enum class CardKind { Set, NewSet };
struct Card {
	std::string id;
	pickpages::Slot slot = pickpages::Slot::Point;
	int fighter = 0;
	CardKind kind = CardKind::Set;
	// A Set card's set; a NewSet card's free own set, the one it builds.
	gems::Choice choice = gems::Choice::None;
	std::string name;
	gems::Unit unit = gems::kEmptyUnit;
	// Why Select does not equip it (the table's rule, or an own set with no gems yet); none where it does.
	std::optional<std::string> refusal;
	// The set the room match takes for this fighter now (savegems::FittedToRule).
	bool equipped = false;
};

// The team's two fighters' own sets: [0] the point's, [1] the partner's (pickpages::SlotIndex).
using TeamSets = std::array<FighterGemSets, 2>;

// `slot`'s fighter's cards in the page's order.
std::vector<Card> Cards(const PlayerPick& pick, const TeamSets& own, gems::Rule rule, pickpages::Slot slot);
// The card of `choice` in `slot`'s cards (a Set card's id).
std::string CardIdOf(pickpages::Slot slot, gems::Choice choice);
// The page's entries: a card per card, in order, then Copy sets from game save. The pad moves by where they are drawn.
std::vector<MenuEntry> Entries(const std::vector<Card>& cards, const gemtext::Words& words, bool editable);
// The card with entry id `id`; null for the copy and any other id.
const Card* CardWithId(const std::vector<Card>& cards, const std::string& id);
// What Y does on `card`, for the hint bar: "Edit", "Copy to my sets"; null where it does nothing (No gems).
const char* EditHint(const Card& card);

// The gem pages' own state: the fighter the Gems page shows and the editor is on, the editor's, and how the editor's last
// store went this visit (the screen sets it after storing; opening the editor starts it Untouched).
struct Session {
	pickpages::Slot slot = pickpages::Slot::Point;
	gempages::Editing editing;
	gempages::SaveState saved = gempages::SaveState::Untouched;
};
// The page's tabs (GameMenu::tabs): a fighter each of the slots the player fills (pickpages::Fills), "Point · Ryu" then
// "Partner · Ken", or "Your fighter · Ryu" alone at a table of pairs; and the one shown.
std::vector<std::pair<std::string, std::string>> FighterTabs(const PlayerPick& pick, std::span<const pickpages::SlotRows> filled);
int TabOf(const Session& session);
// The page shows the filled fighter whose card has the focus (`focus`, an entry id): a page just opened on a card (Open)
// shows that card's fighter. Any other focus (the copy) leaves it.
void Follow(Session& session, const std::string& focus, std::span<const pickpages::SlotRows> filled);

// What the gem pages answer against this frame: the pick, the fighters' own sets as stored, the table's rule, whether the
// pick may change, and the shown fighter's cards built from them (Cards).
struct Context {
	const PlayerPick& pick;
	const TeamSets& own;
	gems::Rule rule;
	bool editable;
	const std::vector<Card>& cards;
};
// What an action on the gem pages did: the pick to store, the set to store (as `session.editing.set` of
// `session.editing.fighter`), whether to copy the game save's sets in, whether to open the list's search, whether the
// picker closes, and a line for the status bar.
struct Outcome {
	std::optional<PlayerPick> pick;
	std::optional<GemSet> set;
	bool copyFromSave = false;
	bool search = false;
	bool close = false;
	std::string notice;
};

// The Gems page over the page shown, on `slot`'s card of its stored set.
void Open(MenuNavigation& nav, pickpages::Slot slot, const PlayerPick& pick);
// An action on the gem pages: `screen` is kPage, gempages::kSetsPage or gempages::kListPage (the page drawn); the
// picker's state says where the Gems page goes back to.
Outcome Answer(const MenuAction& action, const std::string& screen, MenuNavigation& nav, Session& session,
	const pickpages::PickerState& picker, const Context& context);
// The set the editor is on, as stored.
const GemSet& EditedSet(const Session& session, const TeamSets& own);
// The status line after a copy from the game's save.
std::string CopiedLine(const savegems::Copied& copied);

} // namespace sfxte::gemchoice
