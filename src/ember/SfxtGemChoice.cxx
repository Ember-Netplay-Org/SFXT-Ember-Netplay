// SFxT's Gems page (SfxtGemChoice.hxx).
#include "ember/SfxtGemChoice.hxx"

#include "ember/SfxtRoster.hxx"

#include "common/Localization.hxx"
#include "ui/MenuRows.hxx"

#include <algorithm>
#include <string_view>

namespace sfxte::gemchoice {

namespace {

namespace loc = sf4e::loc;
using pickpages::Slot;

// Ember's words on the page (the gems' own come from the game's files).
namespace lines {
constexpr const char* kNewSet = "New set";
constexpr const char* kNoGems = "Carries no gems.";
constexpr const char* kBuilds = "Builds ";
constexpr const char* kForFighter = " for this fighter.";
constexpr const char* kNoGemsYet = "No gems in this set yet.";
constexpr const char* kCasualOnly = "Casual tables only: this table plays the tournament sets.";
constexpr const char* kChoose = "Choose";
constexpr const char* kBuild = "Build";
constexpr const char* kEdit = "Edit";
constexpr const char* kCopyToMine = "Copy to my sets";
constexpr const char* kSetsFull = "Your five sets for this fighter are full. Clear one to copy this set.";
constexpr const char* kSaved = " saved. Only Casual tables play your own sets.";
constexpr const char* kCarries = " carries ";
constexpr const char* kCopy = "Copy sets from game save";
constexpr const char* kCopyDetail =
	"Copies the units you built in the game's Gem Customize into your empty sets, for every fighter. Never replaces a set you built.";
constexpr const char* kNotRead = "The game's save could not be read.";
constexpr const char* kNothingCopied = "Nothing to copy: your sets are already built, or the save has none.";
} // namespace lines

constexpr const char* kCardPrefix = "gem-card-";

std::string RowPrefix(Slot slot)
{
	return kCardPrefix + std::to_string(pickpages::SlotIndex(slot)) + "-";
}

// Why the table's rule does not take `choice`; none where it does.
std::optional<std::string> RuleRefusal(gems::Rule rule, gems::Choice choice)
{
	if (gems::Allows(rule, choice)) return std::nullopt;
	return std::string(rule == gems::Rule::Off ? savegems::RuleLine(rule) : lines::kCasualOnly);
}

// The first own set with nothing in it, name or gems; none while all five are built.
std::optional<int> FirstFree(const FighterGemSets& own)
{
	const auto free = std::find(own.begin(), own.end(), GemSet{});
	return free == own.end() ? std::nullopt : std::optional<int>(static_cast<int>(free - own.begin()));
}

// Whether a fighter has a card for `choice`: No gems and the tournament sets always, a preset where the fighter has it,
// an own set where it holds anything.
bool Shows(gems::Choice choice, const std::optional<gems::Unit>& unit, const FighterGemSets& own)
{
	if (const std::optional<int> set = gems::OwnOf(choice)) return own[static_cast<std::size_t>(*set)] != GemSet{};
	return !gems::PresetOf(choice) || unit.has_value();
}

// A fighter's cards: + New set while an own set is free, the own sets, then No gems, the tournament sets and Capcom's (the
// choices from Own1 on, then those before it).
std::vector<Card> RowOf(Slot slot, const picks::SfxtFighter& member, const FighterGemSets& own, gems::Rule rule)
{
	std::vector<Card> cards;
	if (const std::optional<int> free = FirstFree(own))
		cards.push_back({RowPrefix(slot) + "new", slot, member.id, CardKind::NewSet, gems::OwnChoice(*free), lines::kNewSet});
	const gems::Choice taken = savegems::FittedIn(member.gems, member.id, own, rule);
	const auto add = [&](gems::Choice choice) {
		const std::optional<gems::Unit> unit = savegems::UnitIn(choice, member.id, own);
		if (!Shows(choice, unit, own)) return;
		std::optional<std::string> refusal = RuleRefusal(rule, choice);
		if (!refusal && choice != gems::Choice::None && !unit) refusal = lines::kNoGemsYet;
		cards.push_back({CardIdOf(slot, choice), slot, member.id, CardKind::Set, choice, savegems::NameIn(choice, own),
			unit.value_or(gems::kEmptyUnit), std::move(refusal), choice == taken});
	};
	const int firstOwn = static_cast<int>(gems::OwnChoice(0));
	for (int n = firstOwn; n < gems::kChoices; ++n) add(static_cast<gems::Choice>(n));
	for (int n = 0; n < firstOwn; ++n) add(static_cast<gems::Choice>(n));
	return cards;
}

// The card a fighter's tab opens on: the set in use, else the first.
std::string Landing(const std::vector<Card>& cards)
{
	const auto equipped = std::find_if(cards.begin(), cards.end(), [](const Card& card) { return card.equipped; });
	if (equipped != cards.end()) return equipped->id;
	return cards.empty() ? std::string(kCopyButton) : cards.front().id;
}

constexpr const char* kFighterTab = "gem-fighter-"; // and the slot's index

// The slot a tab names; none for an id that is no fighter's tab.
std::optional<Slot> TabSlot(std::string_view id)
{
	for (const pickpages::SlotRows& slot : pickpages::kSlots)
		if (id == kFighterTab + std::to_string(pickpages::SlotIndex(slot.slot))) return slot.slot;
	return std::nullopt;
}

std::string DetailOf(const Card& card, const gemtext::Words& words)
{
	if (card.refusal) return *card.refusal;
	if (card.kind == CardKind::NewSet) return lines::kBuilds + OwnSetLabel(*gems::OwnOf(card.choice)) + lines::kForFighter;
	return card.choice == gems::Choice::None ? std::string(lines::kNoGems) : gemtext::UnitLine(card.unit, words);
}

// The pick with `slot`'s fighter carrying `choice`.
PlayerPick Carrying(PlayerPick pick, Slot slot, gems::Choice choice)
{
	(pick.team.*pickpages::RowsOf(slot).member).gems = choice;
	return pick;
}

// The editor on own set `set` of the card's fighter.
void OpenEditor(MenuNavigation& nav, Session& session, const Card& card, int set)
{
	session.slot = card.slot;
	session.saved = gempages::SaveState::Untouched;
	gempages::Open(nav, session.editing, card.fighter, set);
}

Outcome Choose(const Card& card, MenuNavigation& nav, Session& session, const pickpages::PickerState& picker, const Context& context)
{
	if (card.kind == CardKind::NewSet) {
		OpenEditor(nav, session, card, *gems::OwnOf(card.choice));
		return {};
	}
	if (card.refusal) return {.notice = *card.refusal};
	Outcome outcome{.pick = Carrying(context.pick, card.slot, card.choice)};
	if (picker.startPage == kPage) {
		outcome.close = true;
		return outcome;
	}
	nav.Return();
	nav.Prefer(pickpages::RowsOf(card.slot).gems);
	return outcome;
}

// Y on a card: an own set (or a new one) opens in the editor; a tournament or Capcom set is copied into the first free own
// set, which opens.
Outcome Edit(const Card& card, MenuNavigation& nav, Session& session, const Context& context)
{
	if (const std::optional<int> set = gems::OwnOf(card.choice)) {
		OpenEditor(nav, session, card, *set);
		return {};
	}
	if (card.choice == gems::Choice::None) return {};
	const std::optional<int> free = FirstFree(context.own[pickpages::SlotIndex(card.slot)]);
	if (!free) return {.notice = lines::kSetsFull};
	OpenEditor(nav, session, card, *free);
	return {.set = GemSet{card.name, card.unit}};
}

// Out of the editor, on the Gems page again: the set built is carried where the table takes it; where it does not,
// the line says which tables do. A set left empty is carried by nobody.
Outcome AfterEditing(MenuNavigation& nav, const Session& session, const Context& context)
{
	const gems::Choice choice = gems::OwnChoice(session.editing.set);
	const picks::SfxtFighter& member = context.pick.team.*pickpages::RowsOf(session.slot).member;
	if (member.id != session.editing.fighter) return {};
	nav.Prefer(CardIdOf(session.slot, choice));
	const FighterGemSets& own = context.own[pickpages::SlotIndex(session.slot)];
	if (!savegems::UnitIn(choice, member.id, own)) {
		if (member.gems != choice) return {};
		return {.pick = Carrying(context.pick, session.slot, gems::Choice::None)};
	}
	const std::string name = savegems::NameIn(choice, own);
	if (!gems::Allows(context.rule, choice)) return {.notice = name + lines::kSaved};
	return {.pick = Carrying(context.pick, session.slot, choice), .notice = roster::FighterAt(member.id)->name + std::string(lines::kCarries) + name + "."};
}

Outcome AnswerPage(const MenuAction& action, MenuNavigation& nav, Session& session, const pickpages::PickerState& picker,
	const Context& context)
{
	if (action.kind == MenuAction::Returned) return {.close = picker.startPage == kPage};
	if (action.kind == MenuAction::Shortcut)
		if (const std::optional<Slot> slot = TabSlot(action.id)) {
			session.slot = *slot;
			nav.Prefer(Landing(Cards(context.pick, context.own, context.rule, *slot)));
			return {};
		}
	if (!context.editable) return {};
	if (action.kind == MenuAction::Activate && action.id == kCopyButton) return {.copyFromSave = true};
	// Select answers the card it was pressed on; Y the card with the focus.
	const bool edit = action.kind == MenuAction::Shortcut && action.id.empty() && action.delta == sf4e::ui::MenuInput::Options;
	if (!edit && action.kind != MenuAction::Activate) return {};
	const Card* card = CardWithId(context.cards, edit ? nav.Focus() : action.id);
	if (!card) return {};
	return edit ? Edit(*card, nav, session, context) : Choose(*card, nav, session, picker, context);
}

} // namespace

std::vector<Card> Cards(const PlayerPick& pick, const TeamSets& own, gems::Rule rule, Slot slot)
{
	return RowOf(slot, pick.team.*pickpages::RowsOf(slot).member, own[pickpages::SlotIndex(slot)], rule);
}

std::string CardIdOf(Slot slot, gems::Choice choice)
{
	return RowPrefix(slot) + std::to_string(static_cast<int>(choice));
}

std::vector<MenuEntry> Entries(const std::vector<Card>& cards, const gemtext::Words& words, bool editable)
{
	std::vector<MenuEntry> entries;
	entries.reserve(cards.size() + 1);
	for (const Card& card : cards) {
		MenuEntry entry = sf4e::ui::Row(card.id, card.name, editable ? DetailOf(card, words) : loc::T("selection.locked_detail"), editable);
		entry.hint = card.kind == CardKind::NewSet ? lines::kBuild : lines::kChoose;
		entry.userText = gems::OwnOf(card.choice).has_value();
		entries.push_back(std::move(entry));
	}
	entries.push_back(sf4e::ui::ConfirmRow(kCopyButton, lines::kCopy, editable ? lines::kCopyDetail : loc::T("selection.locked_detail"), editable));
	return entries;
}

const Card* CardWithId(const std::vector<Card>& cards, const std::string& id)
{
	const auto found = std::find_if(cards.begin(), cards.end(), [&](const Card& card) { return card.id == id; });
	return found == cards.end() ? nullptr : &*found;
}

const char* EditHint(const Card& card)
{
	if (gems::OwnOf(card.choice)) return lines::kEdit;
	return card.choice == gems::Choice::None ? nullptr : lines::kCopyToMine;
}

std::vector<std::pair<std::string, std::string>> FighterTabs(const PlayerPick& pick, std::span<const pickpages::SlotRows> filled)
{
	std::vector<std::pair<std::string, std::string>> tabs;
	for (const pickpages::SlotRows& slot : filled)
		tabs.emplace_back(kFighterTab + std::to_string(pickpages::SlotIndex(slot.slot)),
			std::string(slot.name) + gemtext::kSeparator + roster::FighterAt((pick.team.*slot.member).id)->name);
	return tabs;
}

int TabOf(const Session& session)
{
	return static_cast<int>(pickpages::SlotIndex(session.slot));
}

void Follow(Session& session, const std::string& focus, std::span<const pickpages::SlotRows> filled)
{
	for (const pickpages::SlotRows& slot : filled)
		if (focus.starts_with(RowPrefix(slot.slot))) session.slot = slot.slot;
}

void Open(MenuNavigation& nav, Slot slot, const PlayerPick& pick)
{
	nav.Push(kPage);
	nav.Prefer(CardIdOf(slot, (pick.team.*pickpages::RowsOf(slot).member).gems));
}

Outcome Answer(const MenuAction& action, const std::string& screen, MenuNavigation& nav, Session& session,
	const pickpages::PickerState& picker, const Context& context)
{
	if (screen == kPage) return AnswerPage(action, nav, session, picker, context);
	// Back and Done leave the editor for the Gems page.
	if (screen == gempages::kSetsPage && gempages::Leaves(action)) {
		if (action.kind != MenuAction::Returned) nav.Return();
		return AfterEditing(nav, session, context);
	}
	const gempages::Outcome edited = gempages::Answer(action, screen, nav, session.editing, EditedSet(session, context.own), context.editable);
	return {.set = edited.store, .search = edited.search, .notice = edited.notice};
}

const GemSet& EditedSet(const Session& session, const TeamSets& own)
{
	return own[pickpages::SlotIndex(session.slot)][static_cast<std::size_t>(session.editing.set)];
}

std::string CopiedLine(const savegems::Copied& copied)
{
	if (!copied.saveRead) return lines::kNotRead;
	if (copied.sets == 0) return lines::kNothingCopied;
	return "Copied " + std::to_string(copied.sets) + (copied.sets == 1 ? " set" : " sets") + " from the game's save.";
}

} // namespace sfxte::gemchoice
