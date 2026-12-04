// Costumes and custom colours in SFxT Ember (SfxtCostumes.hxx): the game's state read into the flows' frames, what they
// ask carried out, the pictures written, the save's colours read.
#include "ember/SfxtCostumes.hxx"

#include "ember/EmberHost.hxx"
#include "ember/SfxtCostumePass.hxx"
#include "ember/SfxtPick.hxx"
#include "ember/SfxtPickStore.hxx"
#include "ember/SfxtRoster.hxx"
#include "ember/SfxtShell.hxx"
#include "game/CustomizeData.hxx"
#include "game/CustomizeEditor.hxx"
#include "game/MenuFlow.hxx"
#include "game/VersusLaunch.hxx"
#include "preview/PreviewCapture.hxx"
#include "sfxt/GameData.hxx"
#include "sfxt/Sfxt.hxx"

#include "netplay/SettingsStore.hxx"
#include "session/RoomQueries.hxx"
#include "sf4e/sf4e__NetplayFacade.hxx"

#include <windows.h>

#include <cstdlib>
#include <fstream>
#include <iterator>
#include <set>
#include <system_error>

namespace sfxte::costumes {

namespace {

namespace facade = sf4e::NetplayFacade;
namespace fs = std::filesystem;

// The pictures' format: the box, the stored size and the editor's presentation. A change takes them all again.
constexpr int kPictureFormat = 1;
// The pictures' folder may hold at most this much; the pass stops writing past it (155 pictures take about 20 MB).
constexpr std::uintmax_t kFolderLimit = 64ull << 20;

// What the chips are drawn from: the last record read (by fighter and the save's commit count) and the game's palette.
struct ChipSource {
	std::string code;
	std::uint32_t commits = 0;
	sfxt::game::SaveRead saved;
	std::optional<std::array<sfxt::game::PaletteColour, sfxt::game::kPaletteEntries>> palette;
};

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
	std::uint32_t taken = 0;
	std::set<std::string> present; // the picture files in the folder
	ChipSource chips;
};
State s_state;

fs::path Folder()
{
	return fs::path(sf4e::netplay::SettingsStore::DefaultDirectory()) / L"looks";
}

std::optional<CacheStamp> GameStamp()
{
	const std::string* data = sfxt::ReadDataFingerprint();
	if (!data) return std::nullopt;
	return CacheStamp{*data + "|" + roster::Fingerprint(), kPictureFormat};
}

std::string ReadText(const fs::path& file)
{
	std::ifstream in(file, std::ios::binary);
	return std::string(std::istreambuf_iterator<char>(in), {});
}

// The folder as the stamp says: emptied and stamped again when it was made from other game data or another format.
// The names of the pictures in it.
std::set<std::string> OpenFolder(const CacheStamp& stamp)
{
	std::error_code error;
	const fs::path folder = Folder();
	if (ReadStamp(ReadText(folder / L"stamp.txt")) != stamp) {
		fs::remove_all(folder, error);
		fs::create_directories(folder, error);
		std::ofstream(folder / L"stamp.txt", std::ios::binary) << WriteStamp(stamp);
		sfxt::Log("costumes: the pictures' folder is new for this game data (format %d)", stamp.format);
	}
	std::set<std::string> names;
	for (const auto& entry : fs::directory_iterator(folder, error))
		if (entry.path().extension() == L".png") names.insert(entry.path().filename().string());
	return names;
}

std::uintmax_t FolderBytes()
{
	std::uintmax_t bytes = 0;
	std::error_code error;
	for (const auto& entry : fs::directory_iterator(Folder(), error)) bytes += entry.is_regular_file(error) ? entry.file_size(error) : 0;
	return bytes;
}

LookKey KeyOf(int fighter, int costume)
{
	return {roster::FighterAt(fighter)->code, costume};
}

// Every look not yet in the folder: the team's fighters and the remembered ones first, then the roster in order.
std::vector<LookKey> Todo(const std::set<std::string>& present)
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
			if (!present.count(FileName(KeyOf(fighter, costume)))) todo.push_back(KeyOf(fighter, costume));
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

// Where the player's seat is: free to change their look, Ready, or in a match on its way.
SeatState SeatNow()
{
	if (!EmberRuntimeRunning()) return SeatState::Free;
	const auto snapshot = facade::GetRuntimeSnapshotShared();
	if (snapshot->session.match != sf4e::netplay::MatchState::None) return SeatState::MatchStarting;
	if (snapshot->session.readyPending) return SeatState::Ready;
	const auto& room = snapshot->Room();
	const sf4e::room::Place place = sf4e::room::PlaceOf(room, room.localMember);
	if (place.kind != sf4e::room::Place::Kind::Seat) return SeatState::Free;
	const sf4e::room::Table& table = room.tables[static_cast<std::size_t>(place.table)];
	if (table.ready[place.seat]) return SeatState::Ready;
	return table.phase == sf4e::room::TablePhase::Waiting || table.phase == sf4e::room::TablePhase::Idle ? SeatState::Free
		: SeatState::MatchStarting;
}

void TakePicture(IDirect3DDevice9* device, const LookKey& look)
{
	std::string why;
	const ULONGLONG started = GetTickCount64();
	const std::optional<sfxt::preview::Bgra> picture = sfxt::preview::TakeLookPicture(device, &why);
	bool written = false;
	if (picture && FolderBytes() < kFolderLimit) {
		const std::vector<std::uint8_t> png = sfxt::preview::EncodePng(*picture);
		std::ofstream out(Folder() / FileName(look), std::ios::binary);
		out.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
		written = !png.empty() && out.good();
		if (!written) why = "the file could not be written";
	} else if (picture) {
		why = "the pictures' folder is full";
	}
	if (written) {
		s_state.present.insert(FileName(look));
		++s_state.taken;
	}
	sfxt::Log("costumes: %s costume %d %s (%llu ms)%s%s", look.fighter.c_str(), look.costume + 1, written ? "taken" : "NOT taken",
		GetTickCount64() - started, written ? "" : ": ", written ? "" : why.c_str());
	s_state.pass->Captured(written);
}

// The edit a visit saved: the costume and slot the editor showed last when that one changed, else the first that did
// (the player may have looked at another slot before leaving).
void PointAtTheEdit(EditResult& result, const std::optional<sfxt::game::FighterPalettes>& before)
{
	const sfxt::game::SaveRead after = sfxt::game::SavedPalettes(result.asked.fighter);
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

void RunPass(IDirect3DDevice9* device, const Seen& seen)
{
	State& s = s_state;
	if (!s.pass) {
		const std::optional<CacheStamp> stamp = GameStamp();
		if (!stamp || !EmberRuntimeRunning()) return;
		s.present = OpenFolder(*stamp);
		s.pass.emplace(Todo(s.present));
		s.passTotal = s.present.size() + s.pass->Left();
		s.passStarted = GetTickCount64();
		sfxt::Log("costumes: %zu of %zu costume pictures to take", s.pass->Left(), s.passTotal);
	}
	if (s.pass->Finished()) {
		if (!s.passLogged)
			sfxt::Log("costumes: the pass is done: %zu pictures, %zu given up, %.0f s since it started", s.present.size(),
				s.pass->GivenUp().size(), (GetTickCount64() - s.passStarted) / 1000.0);
		s.passLogged = true;
		return;
	}
	// A battle armed for the next Versus (a room's, or the developer's) is a match on its way too.
	const bool mayRun = ShellShown() && SeatNow() == SeatState::Free && !sfxt::game::LaunchArmed() && !s.journey.Active();
	Ask ask;
	const CostumePass::Frame frame = s.pass->Step(mayRun, seen, ask);
	Carry(ask);
	if (frame.pictureMode != s.pictureMode) sfxt::game::SetPictureMode(s.pictureMode = frame.pictureMode);
	if (frame.capture) TakePicture(device, *frame.capture);
}

// SFXT_DEV_EDIT=point|partner (docs/guides/DEV_SWITCHES.md): once, the first frame that fighter's visit can start (at
// the main menu; in a room, seated with both seats filled and not Ready), it starts as "Customize colours" would start it,
// so a two-copy room run can edit while seated with no global input.
void DevEdit()
{
	static const char* slot = std::getenv("SFXT_DEV_EDIT");
	static bool done = false;
	const bool atMenu = PlaceNow() == Place::MainMenu || (s_state.pass && s_state.pass->HoldsGame());
	if (done || !slot || !*slot || !EmberRuntimeRunning() || !atMenu || SeatNow() != SeatState::Free) return;
	const auto snapshot = facade::GetRuntimeSnapshotShared();
	if (snapshot->session.room != sf4e::netplay::RoomState::Idle) {
		const auto& room = snapshot->Room();
		const sf4e::room::Place place = sf4e::room::PlaceOf(room, room.localMember);
		if (place.kind != sf4e::room::Place::Kind::Seat) return;
		const sf4e::room::Table& table = room.tables[static_cast<std::size_t>(place.table)];
		if (!table.p1 || !table.p2) return;
	}
	done = true;
	const picks::SfxtFighter& member = std::string(slot) == "partner" ? CurrentPick().team.partner : CurrentPick().team.point;
	Edit(member.id, member.costume, looks::CustomSlotOf(member.colour).value_or(0));
}

} // namespace

void Frame(IDirect3DDevice9* device)
{
	State& s = s_state;
	DevEdit();
	const Seen seen = Observe();
	if (s.journey.Active()) {
		if (s.pictureMode) sfxt::game::SetPictureMode(s.pictureMode = false); // the player sees their own colours
		Ask ask;
		if (std::optional<EditResult> result = s.journey.Step(seen, sfxt::game::CommitsSeen(), ask)) {
			PointAtTheEdit(*result, s.before);
			sfxt::Log("costumes: back from the editor (%s, costume %d slot %d last shown)%s", result->asked.fighter.c_str(),
				result->editedCostume + 1, result->editedSlot + 1, result->saved ? ", saved" : "");
			s.result = std::move(result);
		}
		Carry(ask);
		return;
	}
	RunPass(device, seen);
}

std::optional<EditRefusal> Edit(int fighter, int costume, int slot)
{
	State& s = s_state;
	if (!roster::FighterAt(fighter)) return EditRefusal::NotAtMainMenu;
	// A pass under the shell is in the mode, not at the main menu: the visit starts once it has stepped aside.
	const Place place = s.pass && s.pass->HoldsGame() ? Place::MainMenu : PlaceNow();
	const std::optional<EditRefusal> refusal =
		s.journey.Start({roster::FighterAt(fighter)->code, costume, slot}, place, SeatNow(), sfxt::game::CommitsSeen());
	if (!refusal) s.before = sfxt::game::SavedPalettes(roster::FighterAt(fighter)->code).palettes;
	sfxt::Log("costumes: the editor for %s costume %d slot %d: %s", roster::FighterAt(fighter)->code, costume + 1, slot + 1,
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

std::string PassStatus()
{
	const State& s = s_state;
	if (!s.pass || s.pass->Finished() || !s.pass->HoldsGame()) return {};
	return "Costume pictures: " + std::to_string(s.passTotal - s.pass->Left()) + " of " + std::to_string(s.passTotal);
}

std::optional<fs::path> PictureFile(int fighter, int costume)
{
	if (!roster::FighterAt(fighter)) return std::nullopt;
	const std::string name = FileName(KeyOf(fighter, costume));
	if (!s_state.present.count(name)) return std::nullopt;
	return Folder() / name;
}

std::uint32_t PicturesTaken()
{
	return s_state.taken;
}

std::optional<std::array<Chip, looks::kClusters>> SlotChips(int fighter, int costume, int slot)
{
	const roster::Fighter* entry = roster::FighterAt(fighter);
	if (!entry || costume < 0 || costume >= sfxt::game::kSaveCostumes || slot < 0 || slot >= sfxt::game::kSaveSlots) return std::nullopt;
	// Drawn every frame the look shows: the record is read again only for another fighter or after the editor saved.
	ChipSource& source = s_state.chips;
	if (source.code != entry->code || source.commits != sfxt::game::CommitsSeen() || !source.saved.palettes) {
		source.saved = sfxt::game::SavedPalettes(entry->code);
		source.code = entry->code;
		source.commits = sfxt::game::CommitsSeen();
	}
	if (!source.palette) source.palette = sfxt::game::GamePalette();
	const sfxt::game::SaveRead& saved = source.saved;
	const auto& palette = source.palette;
	if (!saved.palettes || !palette) return std::nullopt;
	std::array<Chip, looks::kClusters> chips{};
	const sfxt::game::LaunchPalette& ids = (*saved.palettes)[static_cast<std::size_t>(costume)][static_cast<std::size_t>(slot)];
	for (std::size_t cluster = 0; cluster < looks::kClusters; ++cluster) {
		const int id = ids[cluster];
		if (const std::optional<std::size_t> at = sfxt::game::PaletteEntryOf(id)) {
			const sfxt::game::PaletteColour& colour = (*palette)[*at];
			chips[cluster] = {colour.r, colour.g, colour.b, Chip::Kind::Palette};
		} else {
			chips[cluster].kind = id == 0 ? Chip::Kind::OwnFirst : Chip::Kind::OwnSecond;
		}
	}
	return chips;
}

sf4e::selection::SeatPayload PayloadFor(const sf4e::selection::Pick& pick)
{
	picks::SfxtTeam team = picks::FromPick(pick);
	for (picks::SfxtFighter* fighter : {&team.point, &team.partner}) {
		const std::optional<int> slot = looks::CustomSlotOf(fighter->colour);
		const roster::Fighter* entry = roster::FighterAt(fighter->id);
		if (!slot || !entry || fighter->costume < 0 || fighter->costume >= sfxt::game::kSaveCostumes) continue;
		const sfxt::game::SaveRead saved = sfxt::game::SavedPalettes(entry->code);
		if (saved.palettes) {
			fighter->palette = (*saved.palettes)[static_cast<std::size_t>(fighter->costume)][static_cast<std::size_t>(*slot)];
		} else {
			sfxt::Log("costumes: %s's custom colour %d goes as its own colours: %s", entry->code, *slot + 1, sfxt::game::Describe(saved.error));
		}
	}
	return picks::ToPayload(team);
}

} // namespace sfxte::costumes
