// The player's visit to the game's Customize editor (SfxtCostumes.hxx): the game's state read into the journey's frames,
// and what it asks carried out.
#include "ember/SfxtCostumes.hxx"

#include "ember/EmberHost.hxx"
#include "ember/SfxtLookCache.hxx"
#include "ember/SfxtRoster.hxx"
#include "ember/SfxtSaveColours.hxx"
#include "game/CustomizeData.hxx"
#include "game/CustomizeEditor.hxx"
#include "game/MenuFlow.hxx"
#include "sfxt/Sfxt.hxx"

#include "session/RoomQueries.hxx"
#include "sf4e/sf4e__NetplayFacade.hxx"

#include <string>
#include <utility>

namespace sfxte::costumes {

namespace {

namespace facade = sf4e::NetplayFacade;

struct State {
	EditorJourney journey;
	std::optional<sfxt::game::FighterPalettes> before; // the visited fighter's record as the visit started
	std::optional<EditResult> result;
	std::uint32_t editorFrames = 0; // the editor's frame count on the last frame of a visit (a change: it ran)
	Opening pictures = Opening::Reading; // the pictures' folder: Reading until it is open (or cannot be)
};
State s_state;

Place PlaceNow()
{
	switch (sfxt::game::CurrentScreen()) {
	case sfxt::game::Screen::MainMenu: return Place::MainMenu;
	case sfxt::game::Screen::MainMenuLoading: return Place::MenuLoading;
	case sfxt::game::Screen::EnteringCustomize: return Place::Entering;
	case sfxt::game::Screen::Customizing: return Place::Customizing;
	default: return Place::Elsewhere;
	}
}

Seen Observe()
{
	const sfxt::game::EditorView editor = sfxt::game::Editor();
	Seen seen;
	seen.place = PlaceNow();
	seen.editorOpen = editor.frames != s_state.editorFrames;
	s_state.editorFrames = editor.frames;
	seen.fighter = editor.fighter;
	seen.costume = editor.costume;
	seen.slot = editor.slot;
	return seen;
}

void Carry(const Ask& ask)
{
	if (ask.enter) {
		sfxt::game::MarkHelpSeen(); // Ember lands in the editor itself: the help explains a select the player never walks
		sfxt::game::EnterCustomize();
	}
	if (ask.press) sfxt::game::PressMenuButton(ask.press);
}

// The local member's seat, if they sit at a table.
const sf4e::room::Table* SeatTable(const facade::RuntimeSnapshot& snapshot, int* seat)
{
	const auto& room = snapshot.Room();
	const sf4e::room::Place place = sf4e::room::PlaceOf(room, room.localMember);
	if (place.kind != sf4e::room::Place::Kind::Seat) return nullptr;
	*seat = place.seat;
	return &room.tables[static_cast<std::size_t>(place.table)];
}

// Where the player's seat is: free to change their look, Ready, or in a match on its way (the room's own rule for a
// change of fighter or appearance, ChangingFighterHold). After a game (post-match, or one that failed) the seat is as
// free as before it until a Ready.
SeatState SeatNow()
{
	if (!EmberRuntimeRunning()) return SeatState::Free;
	const auto snapshot = facade::GetRuntimeSnapshotShared();
	if (sf4e::netplay::Fighting(snapshot->session.match)) return SeatState::MatchStarting;
	if (snapshot->session.readyPending) return SeatState::Ready;
	int seat = 0;
	const sf4e::room::Table* table = SeatTable(*snapshot, &seat);
	if (!table) return SeatState::Free;
	switch (sf4e::room::ChangingFighterHold(*table, seat, false)) {
	case sf4e::room::SeatHold::None: return SeatState::Free;
	case sf4e::room::SeatHold::UnreadyFirst: return SeatState::Ready;
	default: return SeatState::MatchStarting;
	}
}

// The edit a visit saved: the costume and slot the editor showed last when that one changed, else the first that did
// (the player may have looked at another slot before leaving).
void PointAtTheEdit(EditResult& result, const std::optional<sfxt::game::FighterPalettes>& before)
{
	const sfxt::game::SaveRead& after = SavedRecord(result.asked.fighter.c_str());
	if (!before || !after.palettes) return;
	const auto changed = [&](int costume, int slot) {
		return costume >= 0 && costume < sfxt::game::kSaveCostumes && slot >= 0 && slot < sfxt::game::kSaveSlots &&
			(*before)[costume][slot] != (*after.palettes)[costume][slot];
	};
	if (changed(result.editedCostume, result.editedSlot)) return;
	for (int costume = 0; costume < sfxt::game::kSaveCostumes; ++costume)
		for (int slot = 0; slot < sfxt::game::kSaveSlots; ++slot)
			if (changed(costume, slot)) {
				result.editedCostume = costume;
				result.editedSlot = slot;
				return;
			}
}

// The pictures' folder the picker draws from, opened once the game data's fingerprint is known (the package's pictures
// fill in what it lacks), then framed again if its pictures were framed by another rule.
void OpenPictures(State& s)
{
	if (s.pictures == Opening::Reading) {
		const std::optional<CacheStamp> stamp = GameStamp();
		if (!stamp) return;
		s.pictures = OpenLooks(*stamp);
	}
	if (s.pictures == Opening::Open) FrameLooks();
}

} // namespace

void Frame()
{
	State& s = s_state;
	OpenPictures(s);
	if (!s.journey.Active()) return;
	const Seen seen = Observe();
	const EditorJourney::Stage stage = s.journey.Now();
	Ask ask;
	std::optional<EditResult> result = s.journey.Step(seen, sfxt::game::CommitsSeen(), ask);
	// The player has the editor from here: what it shows (a costume the editor does not offer would leave it on its own).
	if (stage == EditorJourney::Stage::Opening && s.journey.Now() == EditorJourney::Stage::Editing)
		sfxt::Log("costumes: the editor is the player's on %s costume %d custom %d", seen.fighter.c_str(), seen.costume + 1, seen.slot + 1);
	Carry(ask);
	if (!result) return;
	sfxt::game::ClearFighter(); // the game's own Customize has its select again
	if (result->saved) PointAtTheEdit(*result, s.before);
	sfxt::Log("costumes: back from the editor (%s, costume %d custom %d)%s", result->asked.fighter.c_str(), result->editedCostume + 1,
		result->editedSlot + 1, result->saved ? ", saved" : "");
	s.before.reset();
	s.result = std::move(result);
}

std::optional<EditRefusal> Edit(int fighter, int costume, int slot)
{
	State& s = s_state;
	const roster::Fighter* entry = roster::FighterAt(fighter);
	const std::optional<EditRefusal> refusal = !entry || !sfxt::game::EditorVisitsAvailable() ? EditRefusal::Unavailable
		: s.journey.Start({entry->code, costume, slot}, PlaceNow(), SeatNow(), sfxt::game::CommitsSeen());
	const char* code = entry ? entry->code : "?";
	sfxt::Log("costumes: the editor for %s costume %d custom %d: %s", code, costume + 1, slot + 1, refusal ? Describe(*refusal) : "opening");
	if (refusal) return refusal;
	s.before = SavedRecord(entry->code).palettes;
	s.editorFrames = sfxt::game::Editor().frames;
	sfxt::game::ChooseFighter(entry->code);
	return std::nullopt;
}

void LeaveEditor()
{
	s_state.journey.Leave();
}

SeatState Seat()
{
	return SeatNow();
}

bool PlayerInEditor()
{
	return s_state.journey.Active();
}

std::optional<EditResult> TakeEditResult()
{
	return std::exchange(s_state.result, std::nullopt);
}

} // namespace sfxte::costumes
