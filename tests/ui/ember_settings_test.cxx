// SETTINGS: SF4 Ember's Online Play settings on disk for SFxT Ember (src/sfxt/ui/EmberSettings.cxx) in a folder of the
// test's own: what is saved reads back (the name, the delay row, Create's Public, the controller interface's prompts,
// mappings and layouts, the last room), a missing file is a first start, a file that cannot be used gives the defaults,
// says why and is kept aside, a save replaces the file in one step, the writer keeps the newest. Then what the glue
// does with them (src/sfxt/ui/EmberOnline.cxx): a change counts for the save, Ready and the room's delay row carry the
// choice, a join keeps its code, a created room plays each fighter's own delay, the delay a match plays at. And the
// first start's "no save yet" (src/sfxt/FirstStart.hxx) on made-up Documents folders.
#include "FirstStart.hxx"
#include "ui/EmberOnline.hxx"
#include "ui/EmberSettings.hxx"
#include "test_support.hxx"
#include "../../src/xlive/core/SettingsFile.hxx" // header only: no xlive code is linked here

#include <common/InputDelay.hxx>

#include <windows.h>

#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <tuple>
#include <vector>

using namespace sfxt;
namespace fs = std::filesystem;
namespace np = sf4e::netplay;
namespace st = ember::settings;
using ember::Online;
using native::Effect;
using native::Inputs;
using sf4e::ui::ShellAction;

namespace {

const char* const kVersion = "1-0badf00d";

// xlive reads the file the sidecar writes (I1 NAME): the same name and version, or a saved name is never signed in with.
constexpr bool SameText(const wchar_t* a, const wchar_t* b) {
	for (; *a && *a == *b; ++a, ++b) {}
	return *a == *b;
}
static_assert(SameText(xlive::kSettingsFile, ember::settings::kFileName), "xlive reads another settings file than the sidecar writes");
static_assert(xlive::kSettingsVersion == ember::settings::kVersion, "xlive reads another settings version than the sidecar writes");

// A new empty folder under %TEMP% for one case.
fs::path Folder(const char* name) {
	const fs::path dir = fs::temp_directory_path() / ("sfxt-settings-test-" + std::to_string(GetCurrentProcessId())) / name;
	std::error_code ec;
	fs::remove_all(dir, ec);
	fs::create_directories(dir);
	return dir;
}
void Write(const fs::path& file, const std::string& text) {
	fs::create_directories(file.parent_path());
	std::ofstream(file, std::ios::binary) << text;
}
std::string Read(const fs::path& file) {
	std::ifstream in(file, std::ios::binary);
	return {std::istreambuf_iterator<char>(in), {}};
}
std::vector<std::string> Names(const fs::path& dir) {
	std::vector<std::string> names;
	for (const auto& e : fs::directory_iterator(dir)) names.push_back(e.path().filename().string());
	return names;
}

st::Saved Edited() {
	st::Saved s;
	s.preferences.displayName = "Kazuya";
	s.preferences.autoInputDelay = false;
	s.preferences.inputDelay = 3;
	s.preferences.roomPublic = true;
	s.preferences.buttonPrompts = sf4e::gamepads::ButtonPrompts::PlayStation;
	s.preferences.controllerLayer = false;
	s.preferences.controllerMappings = {{"03000000de280000ff11000001000000", "a:b0,b:b1"}};
	sf4e::gamepads::StoredLayout layout;
	layout.identity = {"guid-1", "serial-1", "path-1", "Stick"};
	layout.buttons[0] = 0x80;
	layout.buttons[1] = 0x40;
	layout.edited = 1700000000;
	s.preferences.buttonLayouts = {layout};
	s.preferences.tvMode = true;
	s.preferences.roomColumn = 44;
	s.preferences.tableRules.roundCount = 5;
	s.lastRoom = "7K3M0X1RT9PZ";
	s.hostedRooms = {"R6Q4-NSP0-RYZN", "5VEP-MZT8-HFVW"};
	return s;
}

void SavedReadsBack() {
	const fs::path dir = Folder("round-trip");
	const st::Saved defaults;
	const st::Loaded none = st::Load(dir, defaults);
	CHECK(none.status == st::Loaded::Status::Missing);
	CHECK(none.saved == defaults);
	// No data dir at all reads as a first start too.
	CHECK(st::Load(dir / "not-there", defaults).status == st::Loaded::Status::Missing);

	const st::Saved edited = Edited();
	std::string error;
	CHECK(st::Save(dir, edited, error));
	CHECK(error.empty());
	// One file, no pending copy left beside it: the save replaced it in one step.
	CHECK(Names(dir) == std::vector<std::string>{"ember-settings.json"});
	const nlohmann::json doc = nlohmann::json::parse(Read(dir / st::kFileName));
	CHECK_EQ(doc["version"].get<int>(), st::kVersion);
	CHECK_EQ(doc["player"]["displayName"].get<std::string>(), std::string("Kazuya"));
	CHECK(doc["player"]["autoInputDelay"] == false && doc["player"]["inputDelay"] == 3);
	CHECK(doc["player"]["roomDefaults"]["public"] == true);
	CHECK_EQ(doc["lastRoom"].get<std::string>(), std::string("7K3M0X1RT9PZ"));
	CHECK(doc["hostedRooms"] == nlohmann::json({"R6Q4-NSP0-RYZN", "5VEP-MZT8-HFVW"}));

	const st::Loaded back = st::Load(dir, defaults);
	CHECK(back.status == st::Loaded::Status::Read);
	CHECK(back.saved == edited);
	const np::PlayerPreferences& p = back.saved.preferences;
	CHECK_EQ(p.displayName, std::string("Kazuya"));
	CHECK(!p.autoInputDelay && p.inputDelay == 3);
	CHECK(p.roomPublic && p.tvMode && p.roomColumn == 44 && p.tableRules.roundCount == 5);
	CHECK(p.buttonPrompts == sf4e::gamepads::ButtonPrompts::PlayStation && !p.controllerLayer);
	CHECK(p.controllerMappings == edited.preferences.controllerMappings);
	CHECK(p.buttonLayouts.size() == 1 && p.buttonLayouts[0] == edited.preferences.buttonLayouts[0]);
	CHECK_EQ(back.saved.lastRoom, std::string("7K3M0X1RT9PZ"));
	CHECK(back.saved.hostedRooms == edited.hostedRooms);

	// Saved again over the old one: the newer reads back.
	st::Saved again = edited;
	again.preferences.autoInputDelay = true;
	again.lastRoom.clear();
	CHECK(st::Save(dir, again, error));
	const st::Loaded twice = st::Load(dir, defaults);
	CHECK(twice.status == st::Loaded::Status::Read && twice.saved.preferences.autoInputDelay && twice.saved.lastRoom.empty());
	CHECK(Names(dir) == std::vector<std::string>{"ember-settings.json"});
}

void BadFilesGiveTheDefaults() {
	st::Saved defaults;
	defaults.preferences.displayName = "Player";
	struct Case { const char* name; std::string text; };
	const Case cases[] = {
	    {"not-json", "{"},
	    {"not-object", "[1, 2]"},
	    {"no-version", R"({"player": {"displayName": "Kazuya"}})"},
	    {"newer-version", R"({"version": 2, "player": {"displayName": "Kazuya"}})"},
	    {"name-not-text", R"({"version": 1, "player": {"displayName": 5}})"},
	    {"name-too-long", R"({"version": 1, "player": {"displayName": "abcdefghijklmnopqrstuvwxyz0123456789"}})"},
	    {"column-out-of-range", R"({"version": 1, "player": {"roomColumn": 999}})"},
	    {"bool-not-bool", R"({"version": 1, "player": {"tvMode": "yes"}})"},
	    {"room-defaults-bad", R"({"version": 1, "player": {"roomDefaults": {"public": "yes"}}})"},
	    {"last-room-not-text", R"({"version": 1, "lastRoom": 7})"},
	};
	for (const Case& c : cases) {
		const fs::path dir = Folder(c.name);
		Write(dir / st::kFileName, c.text);
		const st::Loaded loaded = st::Load(dir, defaults);
		if (loaded.status != st::Loaded::Status::Defaults) std::fprintf(stderr, "case %s\n", c.name);
		CHECK(loaded.status == st::Loaded::Status::Defaults);
		CHECK(!loaded.why.empty());
		CHECK(loaded.saved == defaults);
		// Kept aside for the player, so the next save does not lose it unseen.
		CHECK(!fs::exists(dir / st::kFileName));
		CHECK_EQ(Read(dir / st::kBadFileName), c.text);
	}
	// hostedRooms is advisory: a bad entry, or a bad key, is skipped and said; the rest of the file is read.
	for (const auto& [name, text, kept] : {std::tuple{"hosted-not-text", R"({"version": 1, "lastRoom": "QW3R", "hostedRooms": ["R6Q4", 7]})",
	                                                  std::vector<std::string>{"R6Q4"}},
	                                       std::tuple{"hosted-not-list", R"({"version": 1, "lastRoom": "QW3R", "hostedRooms": "R6Q4"})",
	                                                  std::vector<std::string>{}}}) {
		const fs::path dir = Folder(name);
		Write(dir / st::kFileName, text);
		const st::Loaded loaded = st::Load(dir, defaults);
		CHECK(loaded.status == st::Loaded::Status::Read);
		CHECK(loaded.why.rfind("hostedRooms ignored: ", 0) == 0);
		CHECK_EQ(loaded.saved.lastRoom, std::string("QW3R"));
		CHECK(loaded.saved.hostedRooms == kept);
		CHECK(fs::exists(dir / st::kFileName) && !fs::exists(dir / st::kBadFileName));
	}
	// An older bad file is replaced by the newer one.
	const fs::path dir = Folder("bad-twice");
	Write(dir / st::kBadFileName, "older");
	Write(dir / st::kFileName, "{");
	CHECK(st::Load(dir, defaults).status == st::Loaded::Status::Defaults);
	CHECK_EQ(Read(dir / st::kBadFileName), std::string("{"));
	// A file with only some keys keeps the defaults for the others; an odd delay is SF4 Ember's default delay.
	const fs::path some = Folder("some-keys");
	Write(some / st::kFileName, R"({"version": 1, "player": {"displayName": "Akira", "inputDelay": 99, "autoInputDelay": false}})");
	const st::Loaded partial = st::Load(some, defaults);
	CHECK(partial.status == st::Loaded::Status::Read);
	CHECK_EQ(partial.saved.preferences.displayName, std::string("Akira"));
	CHECK(!partial.saved.preferences.autoInputDelay && partial.saved.preferences.inputDelay == sf4e::DefaultInputDelay);
	CHECK(partial.saved.preferences.roomColumn == defaults.preferences.roomColumn);
}

// What DllMain reads before the game starts (Sidecar.cxx): the saved Faster display, else on; never moves a file aside.
void FasterDisplayAtBoot() {
	CHECK(st::ReadFasterDisplay(Folder("faster-missing")));
	CHECK(st::ReadFasterDisplay(fs::path())); // no data dir
	st::Saved off;
	off.preferences.fasterDisplay = false;
	const fs::path saved = Folder("faster-off");
	std::string error;
	CHECK(st::Save(saved, off, error));
	CHECK(!st::ReadFasterDisplay(saved));
	off.preferences.fasterDisplay = true;
	CHECK(st::Save(saved, off, error));
	CHECK(st::ReadFasterDisplay(saved));
	for (const auto& [name, text] : {std::pair{"faster-bad", "{"}, std::pair{"faster-newer", R"({"version": 2, "player": {"fasterDisplay": false}})"}}) {
		const fs::path dir = Folder(name);
		Write(dir / st::kFileName, text);
		CHECK(st::ReadFasterDisplay(dir));
		CHECK(fs::exists(dir / st::kFileName) && !fs::exists(dir / st::kBadFileName));
	}
}

void WriterKeepsTheNewest() {
	const fs::path dir = Folder("writer") / "data";
	{
		st::Writer writer(dir);
		st::Saved s = Edited();
		for (int delay = 0; delay <= sf4e::MaximumInputDelay; ++delay) {
			s.preferences.inputDelay = delay;
			writer.Queue(s);
		}
		writer.Flush();
		const st::Writer::Status status = writer.GetStatus();
		CHECK(status.written >= 1 && status.error.empty());
		CHECK(st::Load(dir, {}).saved.preferences.inputDelay == sf4e::MaximumInputDelay);
		// What is queued at Stop is still written.
		s.lastRoom = "AAAA";
		writer.Queue(s);
	}
	CHECK_EQ(st::Load(dir, {}).saved.lastRoom, std::string("AAAA"));
}

void DelayChoices() {
	np::PlayerPreferences p;
	p.autoInputDelay = true;
	p.inputDelay = 4;
	CHECK_EQ(st::RoomDelay(p), 0);
	p.autoInputDelay = false;
	CHECK_EQ(st::RoomDelay(p), 4);
	// The room's 0 is Auto: SF4 Ember's fixed 0 plays at the room's smallest fixed delay.
	p.inputDelay = 0;
	CHECK_EQ(st::RoomDelay(p), 1);

	room::Match m;
	m.machines = {{0, 0x3, 3}, {1, 0xC, 0}};
	m.rules.delay = room::DelayPolicy::Own;
	CHECK_EQ(ember::MatchDelay(m, 0), 3);
	CHECK_EQ(ember::MatchDelay(m, 1), 0);
	CHECK_EQ(ember::MatchDelay(m, 2), 0); // a spectator
	m.rules.delay = room::DelayPolicy::Shared;
	CHECK_EQ(ember::MatchDelay(m, 1), 3);
	m.rules.delay = room::DelayPolicy::Auto;
	CHECK_EQ(ember::MatchDelay(m, 0), 0);
}

EmberNetMember Member(int seat, const char* name) {
	EmberNetMember m{};
	m.seat = seat;
	m.gen = 1;
	m.up = 1;
	m.rttMs = 40;
	strncpy_s(m.name, name, _TRUNCATE);
	return m;
}
Inputs Bridge(int self, const std::vector<const char*>& names) {
	Inputs in;
	in.version = kVersion;
	in.ticket = "7K3M0X1RT9PZ";
	for (std::size_t i = 0; i < names.size(); ++i) in.members.push_back(Member(static_cast<int>(i), names[i]));
	if (self >= 0) { in.seated = true; in.self = in.members[self]; }
	return in;
}
ShellAction Command(np::CommandKind kind, std::string invitation = {}) {
	ShellAction a;
	a.command.kind = kind;
	a.command.invitation = std::move(invitation);
	return a;
}

void GlueCarriesTheSettings() {
	Online online;
	const Inputs home = Bridge(-1, {});
	const std::uint64_t start = online.SettingsRevision();
	// Ported: what the port has no use for stays off, whatever a file said.
	np::PlayerPreferences loaded;
	loaded.roomShowChat = true;
	loaded.welcomed = false;
	loaded.roomCapacity = 16;
	const np::PlayerPreferences ported = ember::Ported(loaded);
	CHECK(!ported.roomShowChat && ported.welcomed && ported.roomCapacity == room::kMaxMembers);

	// A save from Settings counts for the disk.
	ShellAction save = Command(np::CommandKind::SavePreferences);
	save.preferences = online.Preferences();
	save.preferences.autoInputDelay = false;
	save.preferences.inputDelay = 3;
	online.Carry(save, home);
	CHECK(online.SettingsRevision() > start);
	CHECK(!online.View(home).preferences.autoInputDelay);

	// A created room plays each fighter at their own delay (Create's default), and Ready carries the choice.
	ShellAction host = Command(np::CommandKind::HostRoom);
	host.preferences = online.Preferences();
	std::vector<Effect> fx = online.Carry(host, home);
	CHECK(fx.size() == 1 && fx[0].kind == Effect::Kind::Host);
	const Inputs seated = Bridge(0, {"FRaccie"});
	online.Pump(10, seated);
	CHECK(online.Client()->Room()->rules.delay == room::DelayPolicy::Own);
	online.Carry(Command(np::CommandKind::Ready), seated);
	CHECK_EQ(online.Client()->Room()->Find(0)->delay, 3);
	// The room's delay row: Auto, then a number; the ready flag stays.
	const std::uint64_t before = online.SettingsRevision();
	ShellAction row = Command(np::CommandKind::ApplyDelay);
	row.selectedDelay = sf4e::AutoInputDelayChoice;
	online.Carry(row, seated);
	CHECK(online.Preferences().autoInputDelay);
	CHECK(online.SettingsRevision() > before);
	CHECK(online.Client()->Room()->Find(0)->delay == 0 && online.Client()->Room()->Find(0)->ready);
	row.selectedDelay = 2;
	online.Carry(row, seated);
	CHECK(!online.Preferences().autoInputDelay && online.Preferences().inputDelay == 2);
	CHECK_EQ(online.Client()->Room()->Find(0)->delay, 2);
	// Select asks for a recommendation SFxT does not make: nothing changes.
	const std::uint64_t unchanged = online.SettingsRevision();
	row.selectedDelay = -1;
	online.Carry(row, seated);
	CHECK(online.SettingsRevision() == unchanged && online.Preferences().inputDelay == 2);
	CHECK(online.View(seated).canApplyDelay && !online.View(seated).delayLocked);
	CHECK_EQ(online.View(seated).selectedDelay, 2);

	// A join keeps its code for Join next time (trimmed as the room takes it).
	Online guest;
	const std::uint64_t g0 = guest.SettingsRevision();
	fx = guest.Carry(Command(np::CommandKind::JoinInvite, "  5HB2K8M1QZ0A "), home);
	CHECK(fx.size() == 1 && fx[0].kind == Effect::Kind::Join);
	CHECK_EQ(guest.LastRoom(), std::string("5HB2K8M1QZ0A"));
	CHECK(guest.SettingsRevision() > g0);
	// A save that failed shows in Settings.
	guest.SetSettingsError("Cannot create settings file.");
	CHECK_EQ(guest.View(home).settingsError, std::string("Cannot create settings file."));
}

void NoSaveYet() {
	const fs::path docs = Folder("documents");
	CHECK(!firststart::HasSave(docs, true));
	CHECK(!firststart::HasSave(docs, false));
	CHECK(!firststart::HasSave(docs / "not-there", false));
	// The folder alone is not a save (the game makes it before it asks to create the save data).
	fs::create_directories(firststart::SaveRoot(docs) / firststart::kOfflineFolder);
	CHECK(!firststart::HasSave(docs, true));
	// Another user's save only: the offline user (the default) still has none; SFXT_SAVE_XUID=online takes any.
	Write(firststart::SaveRoot(docs) / "00090000e2e00001" / "save.dat", "save");
	CHECK(!firststart::HasSave(docs, true));
	CHECK(firststart::HasSave(docs, false));
	Write(firststart::SaveRoot(docs) / firststart::kOfflineFolder / "save.dat", "save");
	CHECK(firststart::HasSave(docs, true));
	// The room screen holds rooms while there is none (native::Inputs::blocked, as the expiry does).
	Online online;
	Inputs home = Bridge(-1, {});
	home.blocked = firststart::kNoSave;
	CHECK(!online.View(home).canOpenRoom);
	CHECK_EQ(online.View(home).error, std::string(firststart::kNoSave));
	CHECK(online.Carry(Command(np::CommandKind::HostRoom), home).empty());
	CHECK(!online.Client());
}

} // namespace

int main() {
	SavedReadsBack();
	BadFilesGiveTheDefaults();
	FasterDisplayAtBoot();
	WriterKeepsTheNewest();
	DelayChoices();
	GlueCarriesTheSettings();
	NoSaveYet();
	std::error_code ec;
	fs::remove_all(fs::temp_directory_path() / ("sfxt-settings-test-" + std::to_string(GetCurrentProcessId())), ec);
	std::puts("SfxtEmberSettings: all passed");
	return 0;
}
