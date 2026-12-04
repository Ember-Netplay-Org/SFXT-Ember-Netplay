// Who has the game's Customize mode (SfxtCostumes.hxx): the game's state read into the flows' frames, what they ask
// carried out, the pictures taken.
#include "ember/SfxtCostumes.hxx"

#include "ember/EmberHost.hxx"
#include "ember/RoomBattle.hxx"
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

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <variant>

namespace sfxte::costumes {

namespace {

namespace facade = sf4e::NetplayFacade;

// A look on its way into the folder: its frames being grabbed (over one frame, or three for a cut-out); its sources
// taken, waiting for room at the writer (SfxtLookCache); or with the writer until it reports on that ticket.
struct Taken {
	sfxt::preview::LookSources sources;
	std::string how; // what the grab held (HowTaken), for the report's line
};
struct WithWriter {
	LookTicket ticket;
	std::string how;
};
struct Grabbing {
	Grabbing(LookKey key, sfxt::preview::LookStyle style) : look(std::move(key)), stage(std::make_unique<sfxt::preview::LookGrab>(style)) {}
	LookKey look;
	std::chrono::steady_clock::duration spent{}; // the game's frames' time on the grab
	std::variant<std::unique_ptr<sfxt::preview::LookGrab>, Taken, WithWriter> stage;
};

struct State {
	EditorJourney journey;
	std::optional<sfxt::game::FighterPalettes> before; // the visited fighter's record as the visit started
	std::optional<EditResult> result;
	std::optional<CostumePass> pass;
	std::optional<Grabbing> grabbing;
	std::size_t passTotal = 0;
	ULONGLONG passStarted = 0;
	bool passLogged = false;
	bool passUnavailable = false; // the pictures' writer could not start: no pass in this process (logged)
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
// change of fighter or appearance, ChangingFighterHold). After a game (post-match, or one that failed) the seat is as
// free as before it until a Ready: the pass resumes there, and a Ready for rematch sends it aside again.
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

// What the cut-out's frame held, or why there is none: for the log.
std::string HowTaken(const sfxt::preview::LookGrab& grab, const sfxt::preview::LookSources& sources)
{
	if (sfxt::preview::LookStyle::Wall == kLookStyle) return "walled";
	if (!sources.cutOut) return "walled, no cut-out: " + sources.noCutOut;
	const sfxt::preview::twobackdrops::Counts& drawn = grab.Drawn();
	char line[160];
	std::snprintf(line, sizeof line, "cut out: %d backdrop draws left out, %d figure draws, %dx (the scene %dx)", drawn.backdrop, drawn.figure,
		drawn.samples, drawn.sceneSamples);
	return line;
}

long long Ms(std::chrono::steady_clock::duration spent)
{
	return std::chrono::duration_cast<std::chrono::milliseconds>(spent).count();
}

// A grab left before its frames are taken: the look is taken again once the pass has the game back. Sources already
// taken no longer need the frames: they go on to the writer, and its report still tells the pass.
void DropGrab()
{
	if (!s_state.grabbing || !std::holds_alternative<std::unique_ptr<sfxt::preview::LookGrab>>(s_state.grabbing->stage)) return;
	s_state.grabbing.reset();
	s_state.pass->Retake();
}

// One frame of the look on its way: its frames grabbed (only while the grab is taking them), then its sources handed to
// the writer (the encodes and the files are its) as soon as it has room; the pass is told when the writer reports
// (TakeReports).
void GrabFrame(IDirect3DDevice9* device)
{
	Grabbing& g = *s_state.grabbing;
	if (auto* grab = std::get_if<std::unique_ptr<sfxt::preview::LookGrab>>(&g.stage)) {
		const auto started = std::chrono::steady_clock::now();
		const sfxt::preview::LookGrab::Progress progress = (*grab)->Frame(device);
		g.spent += std::chrono::steady_clock::now() - started;
		if (progress == sfxt::preview::LookGrab::Progress::Waiting) return;
		if (progress == sfxt::preview::LookGrab::Progress::Failed) {
			sfxt::Log("costumes: %s costume %d NOT taken (%lld ms): %s", g.look.fighter.c_str(), g.look.costume + 1, Ms(g.spent),
				(*grab)->Failure().c_str());
			s_state.pass->Captured(false);
			s_state.grabbing.reset();
			return;
		}
		std::string how = HowTaken(**grab, (*grab)->Sources());
		g.stage = Taken{std::move((*grab)->Sources()), std::move(how)};
	}
	if (auto* taken = std::get_if<Taken>(&g.stage); taken && WriterHasRoom()) { // else the sources wait a frame or two
		std::string how = std::move(taken->how);
		g.stage = WithWriter{WriteLook(g.look, std::move(taken->sources)), std::move(how)};
	}
}

// The writer's reports: each look written (or not) logged, and the pass told about the one it waits for. A report for a
// grab the pass let go (it stepped aside meanwhile) still puts the look in the folder; the pass takes it again later.
void TakeReports()
{
	while (const std::optional<LookWritten> report = TakeWrittenLook()) {
		const WithWriter* waiting = s_state.grabbing ? std::get_if<WithWriter>(&s_state.grabbing->stage) : nullptr;
		const bool awaited = waiting && waiting->ticket == report->ticket;
		if (report->failure.empty())
			sfxt::Log("costumes: %s costume %d taken (%s; %lld ms in the game's frames, %lld ms written by the writer)", report->key.fighter.c_str(),
				report->key.costume + 1, awaited ? waiting->how.c_str() : "a grab let go", awaited ? Ms(s_state.grabbing->spent) : -1LL,
				report->writeMs);
		else
			sfxt::Log("costumes: %s costume %d NOT taken (%lld ms written by the writer): %s", report->key.fighter.c_str(), report->key.costume + 1,
				report->writeMs, report->failure.c_str());
		if (!awaited) continue;
		s_state.pass->Captured(report->failure.empty());
		s_state.grabbing.reset();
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
	if (s.pass) TakeReports();
	if (!s.pass) {
		const std::optional<CacheStamp> stamp = GameStamp();
		if (s.passUnavailable || !stamp || !EmberRuntimeRunning()) return;
		if (!OpenLooks(*stamp)) {
			s.passUnavailable = true;
			return;
		}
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
		FrameLooks(all, s.pass->GivenUp().empty()); // the backdrop once every look is taken, then the framing rule
		return;
	}
	// A battle armed for the next Versus (a room's, or the developer's) is a match on its way too, and a room match that
	// is entered and not yet closed (its battle, its outro, the way back) holds the game whatever the seat says.
	const bool mayRun = ShellShown() && SeatNow() == SeatState::Free && !sfxt::game::LaunchArmed() && RoomBattles().Idle();
	Ask ask;
	const CostumePass::Frame frame = s.pass->Step(mayRun, seen, ask);
	Carry(ask);
	SetPictureMode(frame.pictureMode);
	if (!frame.pictureMode) DropGrab(); // stepped aside: the frames to come may not show the look
	if (frame.capture) s.grabbing.emplace(*frame.capture, kLookStyle);
	if (s.grabbing) GrabFrame(device);
}

} // namespace

void Frame(IDirect3DDevice9* device)
{
	const Seen seen = Observe();
	// A visit has the mode whenever there is one, from wherever the pass left it; the pass only when there is none.
	if (s_state.journey.Active()) {
		DropGrab();
		RunVisit(seen);
	} else {
		RunPass(device, seen);
	}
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

bool PassHoldsGame()
{
	return s_state.pass && s_state.pass->HoldsGame() && !s_state.journey.Active();
}

} // namespace sfxte::costumes
