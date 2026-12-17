// VersusLaunch (src/game/VersusLaunch.hxx) on fake Settings: what a launch refuses, that every forced field is written,
// and THE determinism property: a Setting built on a machine with four devices and odd options equals one built on a
// clean machine, byte for byte outside the vectors' own pointers, once the launch has been applied.

#include "game/VersusLaunch.hxx"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <optional>
#include <vector>

#include "test_support.hxx"

using namespace sfxt::game;

namespace {

BattleLaunch Launch(Lineup lineup = Lineup::Singles) {
	BattleLaunch launch;
	launch.lineup = lineup;
	launch.teams[0] = {{{'R', 'Y', 'U', 0}, 0, 0}, {{'M', 'G', 'M', 0}, 0, 2}};
	launch.teams[1] = {{{'K', 'A', 'Z', 0}, 1, 4}, {{'J', 'I', 'N', 0}, 2, 0}};
	launch.teams[0].point.voice = Voice::Japanese;
	launch.teams[0].partner.voice = Voice::English;
	launch.teams[1].point.voice = Voice::English;
	launch.teams[1].partner.voice = Voice::Japanese;
	launch.stage = {'E', 'L', 'V', 0};
	launch.floors = Floors::Fixed(2);
	launch.rounds = 1;
	launch.roundSeconds = 30;
	launch.seed = 0x1234ABCD;
	return launch;
}

// The voice the launch's writer (fill::WriteFighters) gives the chara at `slot` (side 1's two, side 2's two).
Voice LaunchVoice(std::size_t slot) {
	const LaunchTeam& team = Launch().teams[slot / 2];
	return slot & 1 ? team.partner.voice : team.point.voice;
}

// The game's +0x104 table as it might read (any 128 bytes do: it is copied as it is).
std::array<std::uint8_t, setting::kScreenDefaultsSize> Defaults() {
	std::array<std::uint8_t, setting::kScreenDefaultsSize> table{};
	for (std::size_t i = 0; i < table.size(); ++i) table[i] = static_cast<std::uint8_t>(i * 7);
	return table;
}

// What create-request reads from a machine (EMBER_VERSUS_RE Q1).
struct Machine {
	std::array<int, 4> devices;   // the device-per-slot list
	int teamMode;                 // the Versus options' team mode index
	int roundsIndex, timerIndex, cpuIndex;
	std::uint8_t screen18, screen1C; // ScreenSettings
	int screen4, screen8;
	bool screenC, wide;
	std::uint32_t clockSeed;
	std::uint8_t junk;            // what the heap and the stack hold where nobody writes
	std::uint16_t gem;            // the gem set the game's select would have given
};
constexpr Machine kClean{{0, -1, -1, -1}, 0, 1, 2, 3, 1, 1, 0, 0, false, true, 0x11111111, 0x00, 0xFFFF};
constexpr Machine kOdd{{0, 1, 2, 3}, 1, 3, 0, 7, 0, 2, -30, 40, true, false, 0x9E3779B9, 0xCD, 0x0021};

// A Setting with its three vectors, as the game's create-request leaves it.
struct FakeSetting {
	std::array<std::uint8_t, setting::kSize> data{};
	std::vector<std::uint8_t> teams, players, charas;

	void Point(std::size_t vector, std::vector<std::uint8_t>& elements) {
		auto** words = reinterpret_cast<std::uint8_t**>(data.data() + vector);
		words[0] = elements.data();
		words[1] = elements.data() + elements.size();
		words[2] = words[1];
	}
	void Bind() {
		Point(setting::kTeams, teams);
		Point(setting::kPlayers, players);
		Point(setting::kCharas, charas);
	}
};

template <class T> void Put(std::uint8_t* p, std::size_t offset, T value) {
	std::memcpy(p + offset, &value, sizeof value);
}
template <class T> T Get(const std::uint8_t* p, std::size_t offset) {
	T value;
	std::memcpy(&value, p + offset, sizeof value);
	return value;
}

// A player record as create-request's stack record makes it: an empty name whose unused inline bytes and last word are
// stack bytes, then the fields it writes.
void AddPlayer(std::vector<std::uint8_t>& players, std::uint8_t junk, int type, int device, int cpu) {
	std::vector<std::uint8_t> record(setting::kPlayerRecord, 0);
	std::memset(record.data() + 1, junk, 15);
	Put<std::uint32_t>(record.data(), 0x14, 15);  // the name's capacity (size 0 at +0x10)
	Put<std::uint32_t>(record.data(), 0x18, junk * 0x01010101u);
	Put<std::uint32_t>(record.data(), 0x5C, junk * 0x01010101u);
	Put<int>(record.data(), 0x1C, type);
	Put<int>(record.data(), 0x20, device);
	Put<int>(record.data(), 0x24, cpu);
	Put<int>(record.data(), 0x28, 1);
	players.insert(players.end(), record.begin(), record.end());
}

// create-request's players, mirrored from its Hex-Rays (C 0x9A4A80, 2026-12-03): side 1 from slots 0 and 1, side 2
// from 2 and 3; team mode index 1 always makes two players a side, else two only where a side's slots hold different
// devices; a side without a device gets a CPU (device 5 when no slot has one).
void CreatePlayers(std::vector<std::uint8_t>& players, std::array<int, 4> d, int teamMode, int cpu, std::uint8_t junk) {
	constexpr int kTeamTable[4] = {0, 1, 0, 0};
	const bool team = kTeamTable[teamMode] == 1;
	if (!team) {
		for (int side = 0; side < 2; ++side) {
			int& a = d[static_cast<std::size_t>(side * 2)];
			int& b = d[static_cast<std::size_t>(side * 2 + 1)];
			if (a == -1) a = b;
			if (b == -1) b = a;
		}
	}
	const bool nobody = d[0] == -1 && d[1] == -1 && d[2] == -1 && d[3] == -1;
	for (int side = 0; side < 2; ++side) {
		const int a = d[static_cast<std::size_t>(side * 2)], b = d[static_cast<std::size_t>(side * 2 + 1)];
		auto add = [&](int device) {
			if (device == -1) AddPlayer(players, junk, 2, nobody ? 5 : -1, cpu);
			else AddPlayer(players, junk, 0, device, -1);
		};
		add(a);
		if (team || (a != b && b != -1)) add(b);
	}
}

// create-request on a machine, with the inputs it reads replaced as a launch of lineup `launched` replaces them (none:
// the machine's own); then the
// game's own writers of the fighters, stage and BGM, which write the launch's data the same on every machine.
FakeSetting BuildOn(const Machine& m, std::optional<Lineup> launched) {
	constexpr int kRounds[4] = {1, 3, 5, 7}, kTimer[4] = {1800, 3600, 5940, -2}, kCpu[8] = {0, 1, 2, 3, 4, 5, 6, 7};
	constexpr int kTeamTable[4] = {0, 1, 0, 0};
	FakeSetting s; // the Setting ctor writes every byte of its own; only the fields below come from the machine
	std::uint8_t* d = s.data.data();
	// The rules' defaults (the group 0 ctor), then create-request's own writes.
	std::memset(d, 0, 0x54);
	Put<int>(d, 0x14, 1);
	Put<int>(d, 0x28, -1);
	Put<int>(d, 0x2C, -1);
	Put<int>(d, 0x30, 15);
	Put<int>(d, 0x48, 5);
	Put<int>(d, 0x00, 1);
	Put<int>(d, 0x04, kCpu[m.cpuIndex]);
	Put<int>(d, 0x08, kRounds[m.roundsIndex]);
	Put<int>(d, 0x0C, kTimer[m.timerIndex]);
	const int teamMode = launched ? ShapeOf(*launched).scramble : m.teamMode;
	Put<int>(d, 0x18, kTeamTable[teamMode] == 1);
	Put<std::uint32_t>(d, 0x70, m.clockSeed);
	// Group 7 from ScreenSettings and the window.
	std::memset(d + 0xB8, 0, 0x104 - 0xB8);
	Put<int>(d, 0xB8, m.screen18);
	Put<int>(d, 0xBC, m.screen1C);
	Put<int>(d, 0xC0, m.wide ? m.screen4 : m.screen4 - 100);
	Put<int>(d, 0xC4, m.wide ? m.screen8 : m.screen8 + 100);
	std::array<std::uint8_t, setting::kScreenDefaultsSize> table = Defaults();
	if (m.screenC) Put<int>(table.data(), 16 * 4, 1);
	std::memcpy(d + setting::kScreenDefaults, table.data(), table.size());
	// The side records: two heap words nobody writes, and the ModeEvent's carry-over (zero for a fresh one; a rematch's
	// counts here).
	s.teams.assign(2 * setting::kTeamRecord, 0);
	for (std::size_t side = 0; side < 2; ++side) {
		std::uint8_t* record = s.teams.data() + side * setting::kTeamRecord;
		std::memset(record + 1, m.junk, 15); // an empty name, its unused bytes the stack's
		Put<std::uint32_t>(record, 0x14, 15);
		Put<std::uint32_t>(record, 0x18, m.junk * 0x01010101u);
		std::memset(record + 0x34, m.junk ? 3 : 0, 0x4C);
		Put<std::uint32_t>(record, 0x2F0, m.junk * 0x01010101u);
		Put<std::uint32_t>(record, 0x300, m.junk * 0x01010101u);
	}
	CreatePlayers(s.players, launched ? ShapeOf(*launched).devices : m.devices, teamMode, kCpu[m.cpuIndex], m.junk);
	// The four chara infos as the game's writers leave them: the launch's fighters (here a fixed pattern) and their
	// voices (fill::WriteFighters), then what a machine's own select would have put in: gems; +0x5A and +0x68 stack bytes.
	s.charas.assign(4 * setting::kCharaRecord, 0);
	for (std::size_t slot = 0; slot < 4; ++slot) {
		std::uint8_t* chara = s.charas.data() + slot * setting::kCharaRecord;
		Put<int>(chara, 0x00, static_cast<int>(100 + slot));
		Put<int>(chara, 0x18, static_cast<int>(LaunchVoice(slot)));
		for (std::size_t gem = 0; gem < 5; ++gem) Put<std::uint16_t>(chara, 0x50 + 2 * gem, m.gem);
		Put<std::uint16_t>(chara, 0x5A, static_cast<std::uint16_t>(m.junk * 0x101));
		Put<std::uint32_t>(chara, 0x68, m.junk * 0x01010101u);
	}
	Put<std::uint32_t>(d, setting::kStage, 0x0A);
	Put<std::uint32_t>(d, setting::kStage + 4, 2);
	std::memset(d + setting::kStage + 8, 0, 8);
	Put<std::uint32_t>(d, setting::kBgm, 0x31);
	s.Bind();
	return s;
}

// The Setting's words that are its vectors' own pointers (each vector's 16 bytes).
bool PointerWord(std::size_t offset) {
	for (const std::size_t v : {setting::kTeams, setting::kPlayers, setting::kCharas})
		if (offset >= v && offset < v + 16) return true;
	return false;
}

void ExpectSame(const FakeSetting& a, const FakeSetting& b) {
	for (std::size_t i = 0; i < setting::kSize; ++i) {
		if (!PointerWord(i) && !setting::IsOwnScreen(i) && a.data[i] != b.data[i]) {
			std::fprintf(stderr, "Setting +0x%zx differs: %02x vs %02x\n", i, a.data[i], b.data[i]);
			CHECK(false);
		}
	}
	CHECK(a.teams == b.teams);
	CHECK(a.players == b.players);
	CHECK(a.charas == b.charas);
}

void RefusesWhatTheGameDoesNotTake() {
	CHECK(!CheckLaunch(Launch()));
	BattleLaunch launch = Launch();
	launch.lineup = static_cast<Lineup>(99);
	CHECK(CheckLaunch(launch) == LaunchRefusal::BadLineup);
	CHECK(std::strcmp(Describe(LaunchRefusal::BadLineup), "?") != 0);
	launch = Launch();
	launch.rounds = 2;
	CHECK(CheckLaunch(launch) == LaunchRefusal::BadRounds);
	launch = Launch();
	launch.roundSeconds = 45;
	CHECK(CheckLaunch(launch) == LaunchRefusal::BadRoundTime);
	launch = Launch();
	launch.teams[1].partner.code = {'J', 'I', 0, 0};
	CHECK(CheckLaunch(launch) == LaunchRefusal::BadFighter);
	launch = Launch();
	launch.teams[0].point.colour = -1;
	CHECK(CheckLaunch(launch) == LaunchRefusal::BadFighter);
	launch = Launch();
	launch.teams[1].point.palette[3] = 64;
	CHECK(CheckLaunch(launch) == LaunchRefusal::BadFighter);
	launch = Launch();
	launch.stage = {};
	CHECK(CheckLaunch(launch) == LaunchRefusal::BadStage);
	launch = Launch();
	launch.floors = Floors::Fixed(-1);
	CHECK(CheckLaunch(launch) == LaunchRefusal::BadStage);
	// The cast's check is the one Training's launch takes too (RequestFill's CheckCast).
	CHECK(ValidTeams(Launch().teams));
	CHECK(ValidStage(Launch().stage, Launch().floors));
	CHECK(!ValidStage({}, Launch().floors));
	CHECK(!ValidStage(Launch().stage, Floors::Fixed(-1)));
	BattleLaunch badFighter = Launch();
	badFighter.teams[0].partner.costume = -1;
	CHECK(!ValidTeams(badFighter.teams));
	CHECK(CheckCast<LaunchRefusal>(badFighter.teams, badFighter.stage, badFighter.floors) == LaunchRefusal::BadFighter);
	// No hooks in a test: nothing can be armed.
	CHECK(ArmLaunch(Launch()) == LaunchRefusal::NotInstalled);
	CHECK(!LaunchArmed());
	CHECK(!TakeLaunchedBattle());
	CHECK(!LaunchedBattle());
}

void WritesEveryForcedField(Lineup players) {
	const LaunchShape shape = ShapeOf(players);
	FakeSetting s = BuildOn(kOdd, players);
	const auto defaults = Defaults();
	ForceSetting(s.data.data(), Launch(players), defaults);
	const std::uint8_t* d = s.data.data();
	CHECK_EQ(Get<int>(d, 0x00), 1);
	CHECK_EQ(Get<int>(d, 0x04), 3);
	CHECK_EQ(Get<int>(d, 0x08), 1);
	CHECK_EQ(Get<int>(d, 0x0C), 1800);
	CHECK_EQ(Get<int>(d, 0x18), players == Lineup::Scramble ? 1 : 0);
	CHECK_EQ(Get<std::uint32_t>(d, 0x70), 0x1234ABCDu);
	CHECK_EQ(Get<int>(d, 0xB8), 1);
	CHECK_EQ(Get<int>(d, 0xBC), 1);
	CHECK_EQ(Get<int>(d, 0xC0), kOdd.screen4 - 100); // this machine's own (a window that is not wide): not forced
	CHECK_EQ(Get<int>(d, 0xC4), kOdd.screen8 + 100);
	CHECK(!std::memcmp(d + setting::kScreenDefaults, defaults.data(), defaults.size()));
	for (std::size_t side = 0; side < 2; ++side) {
		const std::uint8_t* record = s.teams.data() + side * setting::kTeamRecord;
		for (std::size_t i = 0; i < 16; ++i) CHECK_EQ(record[i], std::uint8_t{0});
		CHECK_EQ(Get<std::uint32_t>(record, 0x18), 0u);
		for (std::size_t i = 0x34; i < 0x80; ++i) CHECK_EQ(record[i], std::uint8_t{0});
		CHECK_EQ(Get<std::uint32_t>(record, 0x2F0), 0u);
		CHECK_EQ(Get<std::uint32_t>(record, 0x300), 0u);
	}
	CHECK_EQ(PlayerRecords(d), shape.players);
	for (int index = 0; index < shape.players; ++index) {
		const std::uint8_t* player = s.players.data() + static_cast<std::size_t>(index) * setting::kPlayerRecord;
		for (std::size_t i = 0; i < 16; ++i) CHECK_EQ(player[i], std::uint8_t{0});
		CHECK_EQ(Get<std::uint32_t>(player, 0x18), 0u);
		CHECK_EQ(Get<std::uint32_t>(player, 0x5C), 0u);
		CHECK_EQ(Get<int>(player, 0x1C), 0);
		CHECK_EQ(Get<int>(player, 0x20), index);
		CHECK_EQ(Get<int>(player, 0x24), -1);
	}
	for (std::size_t slot = 0; slot < 4; ++slot) {
		const std::uint8_t* chara = s.charas.data() + slot * setting::kCharaRecord;
		CHECK_EQ(Get<int>(chara, 0x00), static_cast<int>(100 + slot)); // the game's writers' fields stay
		// The voice is the cast writer's (fill::WriteFighters), never this function's: a forced Setting keeps it.
		CHECK_EQ(Get<int>(chara, 0x18), static_cast<int>(LaunchVoice(slot)));
		for (std::size_t gem = 0; gem < 5; ++gem) CHECK_EQ(Get<std::uint16_t>(chara, 0x50 + 2 * gem), std::uint16_t{0xFFFF});
		CHECK_EQ(Get<std::uint16_t>(chara, 0x5A), std::uint16_t{0});
		CHECK_EQ(Get<std::uint32_t>(chara, 0x68), 0u);
	}
}

// THE property the netcode needs, for either shape.
void TwoMachinesBuildTheSameSetting(Lineup players) {
	// Without the launch's inputs the odd machine's create-request makes four player records, and its Setting differs.
	FakeSetting unforced = BuildOn(kOdd, std::nullopt);
	CHECK_EQ(PlayerRecords(unforced.data.data()), 4);
	FakeSetting odd = BuildOn(kOdd, players);
	FakeSetting clean = BuildOn(kClean, players);
	CHECK_EQ(PlayerRecords(odd.data.data()), ShapeOf(players).players);
	CHECK_EQ(PlayerRecords(clean.data.data()), ShapeOf(players).players);
	ForceSetting(odd.data.data(), Launch(players), Defaults());
	ForceSetting(clean.data.data(), Launch(players), Defaults());
	ExpectSame(odd, clean);
	// Forcing twice (VersusEvent::Created, then Started) changes nothing.
	FakeSetting again = odd;
	again.Bind();
	ForceSetting(again.data.data(), Launch(players), Defaults());
	ExpectSame(again, odd);
	// And the dumps two machines' logs compare are equal but for the pointer words.
	const std::vector<std::string> a = DescribeSetting(odd.data.data()), b = DescribeSetting(clean.data.data());
	CHECK_EQ(a.size(), std::size_t{8});
	CHECK_EQ(a.size(), b.size());
	for (std::size_t i = 0; i < a.size(); ++i) CHECK_EQ(a[i], b[i]); // the plain ranges, then the vectors' elements
}

// The stage group as the game's own Versus stage select builds it (S 0x9A8A70): all floors is floor 0 with the
// floor-change gate set, a fixed floor that floor with the gate clear; +0xAC is always 0.
void TheStageGroupCarriesTheFloorAndTheGate() {
	std::array<std::uint32_t, 4> group = fill::StageGroup(0x00AB1234, Floors::All());
	CHECK_EQ(group[0], 0x00AB1234u);
	CHECK_EQ(group[1], 0u);
	CHECK_EQ(group[2], 0u);
	CHECK_EQ(group[3], 1u);
	group = fill::StageGroup(0x00AB1234, Floors::Fixed(2));
	CHECK_EQ(group[1], 2u);
	CHECK_EQ(group[2], 0u);
	CHECK_EQ(group[3], 0u);
}

// What each shape makes create-request build (its model above, C 0x9A4A80): Singles, two records, each side's two slots
// on one device; Scramble and Tag, four records in slot order (side 0 point, partner, side 1 point, partner), each the
// human of its own device: player record k plays chara k (EMBER_2V2.md section 1). Scramble by the team mode option,
// Tag by the four devices alone, so only Scramble sets the Setting's Scramble word.
void TheShapesAreTheGamesOwn() {
	for (const Lineup players : {Lineup::Singles, Lineup::Scramble, Lineup::Tag, Lineup::DuoVsSolo, Lineup::CoopTraining}) {
		const LaunchShape shape = ShapeOf(players);
		std::vector<std::uint8_t> records;
		CreatePlayers(records, shape.devices, shape.scramble, 3, 0);
		CHECK_EQ(records.size(), static_cast<std::size_t>(shape.players) * setting::kPlayerRecord);
		for (int index = 0; index < shape.players; ++index) {
			const std::uint8_t* player = records.data() + static_cast<std::size_t>(index) * setting::kPlayerRecord;
			CHECK_EQ(Get<int>(player, setting::kPlayerKind), setting::kKindPad);
			CHECK_EQ(Get<int>(player, setting::kPlayerDevice), index);
		}
	}
	CHECK_EQ(ShapeOf(Lineup::Singles).players, 2);
	CHECK_EQ(ShapeOf(Lineup::Scramble).players, 4);
	CHECK_EQ(ShapeOf(Lineup::Tag).players, 4);
	CHECK_EQ(ShapeOf(Lineup::Singles).scramble, 0);
	CHECK_EQ(ShapeOf(Lineup::Scramble).scramble, 1);
	CHECK_EQ(ShapeOf(Lineup::Tag).scramble, 0);
	const std::array<int, 4> threeRecords{0, 1, 2, 2};
	for (const Lineup players : {Lineup::DuoVsSolo, Lineup::CoopTraining}) {
		const LaunchShape shape = ShapeOf(players);
		CHECK(shape.devices == threeRecords);
		CHECK_EQ(shape.players, 3);
		CHECK_EQ(shape.scramble, 0);
		CHECK_EQ(SlotsOf(players), 3);
	}
	CHECK_EQ(SeatsOf(Lineup::Singles), 2);
	CHECK_EQ(SeatsOf(Lineup::Scramble), 4);
	CHECK_EQ(SeatsOf(Lineup::Tag), 4);
	CHECK_EQ(SeatsOf(Lineup::DuoVsSolo), 3);
	CHECK_EQ(SeatsOf(Lineup::CoopTraining), 2);
}

// The developer switches' words: Name's word reads back as its lineup, the older words still mean Scramble, and any
// other word (singles included: the switches choose a pair play) is none.
void TheWordsAreTheLineups() {
	for (const Lineup lineup : {Lineup::Scramble, Lineup::Tag, Lineup::DuoVsSolo, Lineup::CoopTraining})
		CHECK(PairLineupOfWord(Name(lineup)) == lineup);
	CHECK(PairLineupOfWord("1") == Lineup::Scramble);
	CHECK(PairLineupOfWord("pairs") == Lineup::Scramble);
	for (const char* other : {"", "0", "singles", "Tag", "tags", "2"}) CHECK(!PairLineupOfWord(other));
	CHECK(SidePlayersOf(Lineup::Singles) == SidePlayers::One && SidePlayersOf(Lineup::Tag) == SidePlayers::Two);
	CHECK(SidePlayersOf(Lineup::DuoVsSolo) == SidePlayers::TwoLeft && SidePlayersOf(Lineup::CoopTraining) == SidePlayers::TwoLeft);
	CHECK(SeatsOf(Lineup::DuoVsSolo) == 3 && SeatsOf(Lineup::CoopTraining) == 2);
}

// The one LineupSpec table: invalid enum values fail cleanly, slot topologies match native players vs human seats
// (including CoopTraining's neutral dummy slot 2), and watch/capture/practice eligibility follows the spec.
void TheLineupSpecCoversTopologyEligibilityAndInvalidValues() {
	for (const int raw : {-1, 5, 99}) {
		const auto bad = static_cast<Lineup>(raw);
		CHECK(!ValidLineup(bad));
		CHECK(SpecOf(bad) == nullptr);
		CHECK(std::strcmp(Name(bad), "?") == 0);
		CHECK_EQ(SlotsOf(bad), 0);
		CHECK_EQ(SeatsOf(bad), 0);
		CHECK_EQ(ShapeOf(bad).players, 0);
	}
	const auto badSides = static_cast<SidePlayers>(99);
	CHECK_EQ(SlotsOf(badSides), 0);
	CHECK_EQ(LeftSlotsOf(badSides), 0);

	const LineupSpec* singles = SpecOf(Lineup::Singles);
	const LineupSpec* scramble = SpecOf(Lineup::Scramble);
	const LineupSpec* tag = SpecOf(Lineup::Tag);
	const LineupSpec* duo = SpecOf(Lineup::DuoVsSolo);
	const LineupSpec* coop = SpecOf(Lineup::CoopTraining);
	CHECK(singles && scramble && tag && duo && coop);

	// Director slot mappings and dummy ownership.
	CHECK((singles->directorSlot == std::array<std::uint8_t, 4>{0, 1, kNoSlot, kNoSlot}));
	CHECK((coop->directorSlot == std::array<std::uint8_t, 4>{0, 1, kNoSlot, kNoSlot}));
	CHECK((duo->directorSlot == std::array<std::uint8_t, 4>{0, 2, 1, kNoSlot}));
	CHECK((scramble->directorSlot == std::array<std::uint8_t, 4>{0, 2, 1, 3}));
	CHECK((tag->directorSlot == std::array<std::uint8_t, 4>{0, 2, 1, 3}));
	CHECK(!singles->HasNeutralDummy() && !duo->HasNeutralDummy() && !tag->HasNeutralDummy());
	CHECK(coop->HasNeutralDummy());
	CHECK(coop->OwnsDirectorSlot(0) && coop->OwnsDirectorSlot(1) && !coop->OwnsDirectorSlot(2));
	CHECK(duo->OwnsDirectorSlot(0) && duo->OwnsDirectorSlot(1) && duo->OwnsDirectorSlot(2) && !duo->OwnsDirectorSlot(3));
	CHECK_EQ(singles->leftPlayers, 1);
	CHECK_EQ(duo->leftPlayers, 2);
	CHECK_EQ(coop->leftPlayers, 2);

	// Capture (recording), watcher, and practice eligibility.
	CHECK(singles->allowsWatchers && singles->recordable && !singles->practice);
	CHECK(!scramble->allowsWatchers && !scramble->recordable && !scramble->practice);
	CHECK(!tag->allowsWatchers && !tag->recordable && !tag->practice);
	CHECK(!duo->allowsWatchers && !duo->recordable && !duo->practice);
	CHECK(!coop->allowsWatchers && !coop->recordable && coop->practice);

	// Room grant fit: only Singles allows extra watcher participants beyond human seats.
	CHECK(singles->GrantFits(2, 2, 0) && singles->GrantFits(2, 3, 2));
	CHECK(!singles->GrantFits(2, 1, 0) && !singles->GrantFits(2, 2, 2) && !singles->GrantFits(3, 3, 0));
	CHECK(coop->GrantFits(2, 2, 1) && !coop->GrantFits(2, 3, 0) && !coop->GrantFits(2, 3, 2) && !coop->GrantFits(3, 3, 0));
	CHECK(duo->GrantFits(3, 3, 2) && !duo->GrantFits(3, 4, 3) && !duo->GrantFits(2, 2, 0));
	CHECK(tag->GrantFits(4, 4, 3) && !tag->GrantFits(4, 5, 4));
}

} // namespace

int main() {
	RefusesWhatTheGameDoesNotTake();
	WritesEveryForcedField(Lineup::Singles);
	WritesEveryForcedField(Lineup::Scramble);
	WritesEveryForcedField(Lineup::Tag);
	WritesEveryForcedField(Lineup::DuoVsSolo);
	WritesEveryForcedField(Lineup::CoopTraining);
	TheStageGroupCarriesTheFloorAndTheGate();
	TwoMachinesBuildTheSameSetting(Lineup::Singles);
	TwoMachinesBuildTheSameSetting(Lineup::Scramble);
	TwoMachinesBuildTheSameSetting(Lineup::Tag);
	TwoMachinesBuildTheSameSetting(Lineup::DuoVsSolo);
	TwoMachinesBuildTheSameSetting(Lineup::CoopTraining);
	TheShapesAreTheGamesOwn();
	TheWordsAreTheLineups();
	TheLineupSpecCoversTopologyEligibilityAndInvalidValues();
	std::puts("versus_launch_test: ok");
	return 0;
}
