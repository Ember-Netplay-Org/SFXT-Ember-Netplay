// Who has the game's Customize mode (SfxtCostumes.hxx): the game's state read into the flows' frames, what they ask
// carried out, the pictures taken.
#include "ember/SfxtCostumes.hxx"

#include "ember/EmberHost.hxx"
#include "ember/SfxtCostumePass.hxx"
#include "ember/SfxtLookCache.hxx"
#include "ember/SfxtPickStore.hxx"
#include "ember/SfxtRoster.hxx"
#include "ember/SfxtSaveColours.hxx"
#include "ember/SfxtShell.hxx"
#include "game/CustomizeData.hxx"
#include "game/CustomizeEditor.hxx"
#include "game/MenuFlow.hxx"
#include "game/VersusLaunch.hxx"
#include "preview/PreviewCapture.hxx"
#include "sfxt/Sfxt.hxx"

#include "session/RoomQueries.hxx"
#include "sf4e/sf4e__NetplayFacade.hxx"

#include <windows.h>

#include <cstdlib>
#include <cstring>
#include <set>
#include <string>
#include <utility>

namespace sfxte::costumes {

namespace {

namespace facade = sf4e::NetplayFacade;

// Pictures framed again per frame once the backdrop is known (each a PNG read, a box, a fit and a PNG written).
constexpr int kFramedPerFrame = 2;

struct State {
	EditorJourney journey;
	std::optional<sfxt::game::FighterPalettes> before; // the visited fighter's record as the visit started
	std::optional<EditResult> result;
	std::optional<CostumePass> pass;
	std::size_t passTotal = 0;
	ULONGLONG passStarted = 0;
	bool passLogged = false;
	bool pictureMode = false;
	std::uint32_t editorFrames = 0;
};
State s_state;

LookKey KeyOf(int fighter, int costume)
{
	return {roster::FighterAt(fighter)->code, costume};
}

// Every fighter's every costume, in roster order.
std::vector<LookKey> AllLooks()
{
	std::vector<LookKey> all;
	for (int fighter = 0; fighter < roster::FighterCount(); ++fighter)
		for (int costume = 0; costume < roster::FighterAt(fighter)->costumes; ++costume) all.push_back(KeyOf(fighter, costume));
	return all;
}

// Every look not yet taken: the team's fighters and the remembered ones first, then the roster in order.
std::vector<LookKey> Todo()
{
	std::vector<int> order;
	const PlayerPick& pick = CurrentPick();
	order.push_back(pick.team.point.id);
	order.push_back(pick.team.partner.id);
	for (const auto& [fighter, look] : RememberedLooks()) order.push_back(fighter);
	for (int fighter = 0; fighter < roster::FighterCount(); ++fighter) order.push_back(fighter);
	std::vector<LookKey> todo;
	std::set<int> seen;
	for (const int fighter : order) {
		if (!roster::FighterAt(fighter) || !seen.insert(fighter).second) continue;
		for (int costume = 0; costume < roster::FighterAt(fighter)->costumes; ++costume)
			if (!HasLook(KeyOf(fighter, costume))) todo.push_back(KeyOf(fighter, costume));
	}
	return todo;
}

Place PlaceNow()
{
	switch (sfxt::game::CurrentScreen()) {
	case sfxt::game::Screen::MainMenu: return Place::MainMenu;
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
	seen.handedOver = sfxt::game::FightersHandedOver();
	return seen;
}

void Carry(const Ask& ask)
{
	if (ask.fighter) ask.fighter->empty() ? sfxt::game::ClearFighter() : sfxt::game::ChooseFighter(*ask.fighter);
	if (ask.enter) {
		sfxt::game::MarkHelpSeen(); // Ember lands in the editor itself: the help explains a select the player never walks
		sfxt::game::EnterCustomize();
	}
	if (ask.press) sfxt::game::PressMenuButton(ask.press);
	if (ask.costume && ask.slot) sfxt::game::ShowCostume(*ask.costume, *ask.slot);
}

void SetPictureMode(bool on)
{
	if (on != s_state.pictureMode) sfxt::game::SetPictureMode(s_state.pictureMode = on);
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
// change of fighter or appearance, ChangingFighterHold).
SeatState SeatNow()
{
	if (!EmberRuntimeRunning()) return SeatState::Free;
	const auto snapshot = facade::GetRuntimeSnapshotShared();
	if (snapshot->session.match != sf4e::netplay::MatchState::None) return SeatState::MatchStarting;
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

void TakePicture(IDirect3DDevice9* device, const LookKey& look)
{
	std::string why;
	const ULONGLONG started = GetTickCount64();
	const std::optional<sfxt::preview::Bgra> grab = sfxt::preview::TakeLookSource(device, &why);
	const bool written = grab && WriteLook(look, *grab, &why);
	sfxt::Log("costumes: %s costume %d %s (%llu ms)%s%s", look.fighter.c_str(), look.costume + 1, written ? "taken" : "NOT taken",
		GetTickCount64() - started, written ? "" : ": ", written ? "" : why.c_str());
	s_state.pass->Captured(written);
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

void RunVisit(const Seen& seen)
{
	State& s = s_state;
	SetPictureMode(false); // the player sees their own colours
	Ask ask;
	if (std::optional<EditResult> result = s.journey.Step(seen, sfxt::game::CommitsSeen(), ask)) {
		PointAtTheEdit(*result, s.before);
		sfxt::Log("costumes: back from the editor (%s, costume %d custom %d)%s", result->asked.fighter.c_str(), result->editedCostume + 1,
			result->editedSlot + 1, result->saved ? ", saved" : "");
		s.result = std::move(result);
	}
	Carry(ask);
}

void RunPass(IDirect3DDevice9* device, const Seen& seen)
{
	State& s = s_state;
	if (!s.pass) {
		const std::optional<CacheStamp> stamp = GameStamp();
		if (!stamp || !EmberRuntimeRunning()) return;
		OpenLooks(*stamp);
		s.pass.emplace(Todo());
		s.passTotal = LookCount() + s.pass->Left();
		s.passStarted = GetTickCount64();
		sfxt::Log("costumes: %zu of %zu costume pictures to take", s.pass->Left(), s.passTotal);
	}
	if (s.pass->Finished()) {
		if (!s.passLogged)
			sfxt::Log("costumes: the pass is done: %zu looks, %zu given up, %.0f s since it started", LookCount(),
				s.pass->GivenUp().size(), (GetTickCount64() - s.passStarted) / 1000.0);
		s.passLogged = true;
		static const std::vector<LookKey> all = AllLooks();
		FrameLooks(all, kFramedPerFrame); // the backdrop once every look is taken, then the framing rule
		return;
	}
	// A battle armed for the next Versus (a room's, or the developer's) is a match on its way too.
	const bool mayRun = ShellShown() && SeatNow() == SeatState::Free && !sfxt::game::LaunchArmed();
	Ask ask;
	const CostumePass::Frame frame = s.pass->Step(mayRun, seen, ask);
	Carry(ask);
	SetPictureMode(frame.pictureMode);
	if (frame.capture) TakePicture(device, *frame.capture);
}

// SFXT_DEV_EDIT=point|partner[,<seconds>|,ready] (docs/guides/DEV_SWITCHES.md): that fighter's visit is asked for as
// "Customize colours" asks for it, at the main menu or under the shell; in a room (or with SFXT_DEV_ROOM, once in one)
// only seated with both seats filled. With seconds, that long after it first could be, then every two seconds while
// the room refuses it (each refusal logged), until one starts; with "ready", once, the first frame the seat is Ready (the
// refusal's check). A two-copy room run edits while seated with no global input.
void DevEdit()
{
	static const char* setting = std::getenv("SFXT_DEV_EDIT");
	static const bool roomRun = std::getenv("SFXT_DEV_ROOM") != nullptr;
	static bool done = false;
	static ULONGLONG nextTry = 0;
	if (done || !setting || !*setting || !EmberRuntimeRunning() || PlaceNow() == Place::Elsewhere) return;
	const auto snapshot = facade::GetRuntimeSnapshotShared();
	const bool inRoom = snapshot->session.room != sf4e::netplay::RoomState::Idle;
	int seat = 0;
	const sf4e::room::Table* table = SeatTable(*snapshot, &seat);
	if ((roomRun && !inRoom) || (inRoom && (!table || !table->p1 || !table->p2))) return;
	const char* comma = std::strchr(setting, ',');
	const bool whenReady = comma && std::strcmp(comma + 1, "ready") == 0;
	if (whenReady && SeatNow() != SeatState::Ready) return;
	const ULONGLONG now = GetTickCount64();
	if (!nextTry) nextTry = now + (comma && !whenReady ? std::strtoull(comma + 1, nullptr, 10) * 1000 : 0);
	if (now < nextTry) return;
	nextTry = now + 2000;
	const picks::SfxtFighter& member = std::strncmp(setting, "partner", 7) == 0 ? CurrentPick().team.partner : CurrentPick().team.point;
	done = !Edit(member.id, member.costume, looks::CustomSlotOf(member.colour).value_or(0)) || whenReady;
}

} // namespace

void Frame(IDirect3DDevice9* device)
{
	DevEdit();
	const Seen seen = Observe();
	// A visit has the mode whenever there is one, from wherever the pass left it; the pass only when there is none.
	if (s_state.journey.Active()) RunVisit(seen);
	else RunPass(device, seen);
}

std::optional<EditRefusal> Edit(int fighter, int costume, int slot)
{
	State& s = s_state;
	const roster::Fighter* entry = roster::FighterAt(fighter);
	if (!entry) return EditRefusal::NotAtMainMenu;
	const std::optional<EditRefusal> refusal = s.journey.Start({entry->code, costume, slot}, PlaceNow(), SeatNow(), sfxt::game::CommitsSeen());
	if (!refusal) s.before = SavedRecord(entry->code).palettes;
	sfxt::Log("costumes: the editor for %s costume %d custom %d: %s", entry->code, costume + 1, slot + 1,
		refusal ? Describe(*refusal) : "opening");
	return refusal;
}

void LeaveEditor()
{
	s_state.journey.Leave();
}

bool PlayerInEditor()
{
	return s_state.journey.Active();
}

std::optional<EditResult> TakeEditResult()
{
	return std::exchange(s_state.result, std::nullopt);
}

bool PassHoldsGame()
{
	return s_state.pass && s_state.pass->HoldsGame() && !s_state.journey.Active();
}

} // namespace sfxte::costumes
