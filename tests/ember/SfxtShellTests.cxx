// SFxT Ember's shell side (src/ember): the catalog Ember's shared code checks picks and stages with (every roster fighter,
// the codec through its callbacks, the stages packed with their floors, the table rules), SFxT Ember's identity (its own
// names, no host or repository of anyone else's), the Random stage's roll, the pick store's file (a round trip, and what
// it fits) and the player's name as the rooms and the game's own screens get it.
#include <doctest/doctest.h>

#include "ember/EmberHost.hxx"
#include "ember/PlayerName.hxx"
#include "sfxt/DevLaunch.hxx"
#include "ember/SfxtSettings.hxx"
#include "ember/SfxtCatalog.hxx"
#include "ember/SfxtPick.hxx"
#include "ember/SfxtPickStore.hxx"
#include "ember/SfxtRanks.hxx"
#include "ember/SfxtLook.hxx"
#include "ember/SfxtRoster.hxx"

#include "common/GameCatalog.hxx"
#include "common/Localization.hxx"
#include "common/ProductIdentity.hxx"
#include "common/SelectionPick.hxx"
#include "netplay/AccountRoutes.hxx"
#include "common/RandomPool.hxx" // resolveStage takes one
#include "netplay/SettingsStore.hxx"
#include "ui/GameMenu.hxx"
#include "ui/MenuRows.hxx"
#include "ui/NameMarks.hxx"

#include <algorithm>
#include <cwctype>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

using namespace sfxte;
using sf4e::selection::Pick;


namespace {

std::string Lower(std::string text)
{
	std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
	return text;
}

std::string Lower(const wchar_t* text)
{
	std::string out;
	for (const wchar_t* c = text; c && *c; ++c) out += static_cast<char>(std::towlower(*c));
	return out;
}

picks::SfxtTeam Team(int point, int partner)
{
	picks::SfxtTeam team;
	team.point.id = point;
	team.partner.id = partner;
	return team;
}

} // namespace

// The Gems rule's last choice is the interface's word Off, so a row that guessed a switch from its value would flip
// forward from Off, where there is no further choice, and stay there (HouseWD, 2026-12-07). The row carries the rule's
// choices, so it is a choice row on every choice and each can be picked again.
TEST_CASE("the Gems rule row is a list of its choices, Off included, never a switch")
{
	const ember::GameRule* rule = ember::Catalog().gameRule;
	REQUIRE(rule != nullptr);
	REQUIRE(rule->choiceCount == 3);
	CHECK(std::string(rule->choices[2]) == sf4e::loc::T("common.off"));
	for (std::uint8_t choice = 0; choice < rule->choiceCount; ++choice) {
		const sf4e::ui::MenuEntry row = sf4e::ui::GameRuleRow(*rule, choice, true, "");
		CHECK(row.choices.size() == 3);
		CHECK(row.chosen == "#" + std::to_string(choice));
		CHECK_FALSE(sf4e::ui::MenuValueIsToggle(row));
	}
	// A switch is one because its builder says so, not because its value reads Off.
	CHECK(sf4e::ui::MenuValueIsToggle(sf4e::ui::Switch("wired", "Wired players only", false, "")));
	CHECK_FALSE(sf4e::ui::MenuValueIsToggle(sf4e::ui::Value("max-ping", "Max ping", sf4e::loc::T("common.off"), "")));
}

TEST_CASE("the catalog is usable and holds the whole roster")
{
	const ember::GameCatalog& catalog = ember::Catalog();
	CHECK(ember::Usable(catalog));
	CHECK(catalog.fighterCount == 55);
	CHECK(catalog.fighterCount == roster::FighterCount());
	CHECK(catalog.ultraChoices == catalog.fighterCount); // the partner rides in `ultra`
	CHECK(catalog.costumeLimit == roster::kMaxCostumes);
	CHECK(catalog.colorLimit == looks::kColourChoices);
	CHECK_FALSE(catalog.editions);
	CHECK(catalog.rematchInPlace);
	CHECK_FALSE(catalog.stagesCanBeMissing);
	CHECK(catalog.randomStage == catalog::kRandomStage);
	CHECK_FALSE(catalog.validStage(catalog::kRandomStage)); // resolved before it is sent
	std::set<int> order;
	for (const int id : ember::RosterOrder()) order.insert(id);
	CHECK(order.size() == static_cast<std::size_t>(catalog.fighterCount));
	for (const int showcase : catalog.showcaseFighters) CHECK(ember::ValidFighter(showcase));
}

TEST_CASE("every roster fighter is named and valid as a point with a partner")
{
	const ember::GameCatalog& catalog = ember::Catalog();
	for (int id = 0; id < catalog.fighterCount; ++id) {
		CAPTURE(id);
		CHECK(std::string(catalog.fighterName(id)) == roster::FighterAt(id)->name);
		CHECK(catalog.costumeCount(id) == roster::FighterAt(id)->costumes);
		CHECK_FALSE(catalog.fighterLocked(id, {}));
		const Pick pick = picks::ToPick(Team(id, (id + 1) % catalog.fighterCount));
		CHECK(catalog.validPick(pick, false));
		CHECK(catalog.availablePick(pick, false, {}, nullptr));
	}
}

TEST_CASE("the catalog's rules are the codec's")
{
	const ember::GameCatalog& catalog = ember::Catalog();
	Pick twice = picks::ToPick(Team(3, 3));
	CHECK_FALSE(catalog.validPick(twice, false));
	CHECK(catalog.normalizePick(twice, false, nullptr, nullptr));
	CHECK(catalog.validPick(twice, false));
	CHECK(twice.fighter == 3);
	CHECK(twice.ultra == 4);
	Pick valid = picks::ToPick(Team(0, 1));
	CHECK_FALSE(catalog.normalizePick(valid, false, nullptr, nullptr));
	Pick gems = valid;
	gems.handicap = static_cast<int>(gems::Choice::Preset1); // the point's first Capcom set
	CHECK(catalog.availablePick(gems, false, {}, nullptr));
	gems.handicap = gems::kChoices; // past the thirteen choices
	CHECK_FALSE(catalog.availablePick(gems, false, {}, nullptr));
}

TEST_CASE("the lineup Ember's seats show is the team: the point, then the partner, each in its own look")
{
	const ember::GameCatalog& catalog = ember::Catalog();
	REQUIRE(catalog.lineup != nullptr);
	for (int point = 0; point < catalog.fighterCount; ++point)
		for (int partner = 0; partner < catalog.fighterCount; ++partner) {
			if (point == partner) continue;
			picks::SfxtTeam team = Team(point, partner);
			team.point.costume = roster::FighterAt(point)->costumes - 1;
			team.partner.colour = (partner * 3) % looks::kColourChoices;
			const ember::Lineup shown = ember::LineupOf(picks::ToPick(team));
			REQUIRE(shown.size == 2);
			REQUIRE(shown.fighters[0].fighter == point);
			REQUIRE(shown.fighters[0].costume == team.point.costume);
			REQUIRE(shown.fighters[1].fighter == partner);
			REQUIRE(shown.fighters[1].color == team.partner.colour);
		}
	// A room that has only the point shares the Ultra as -1; a pick naming the point twice names no partner.
	Pick pointOnly = picks::ToPick(Team(7, 8));
	pointOnly.ultra = -1;
	CHECK(ember::LineupOf(pointOnly).size == 2);
	CHECK(ember::LineupOf(pointOnly).fighters[1].fighter == -1);
	CHECK(ember::LineupOf(picks::ToPick(Team(7, 7))).fighters[1].fighter == -1);
	CHECK(ember::LineupOf(picks::ToPick(Team(7, 55))).fighters[1].fighter == -1);
}

TEST_CASE("Versus stages are packed with their floor choices: all floors, then each fixed floor of a stage with more than one")
{
	using roster::Floors;
	const ember::GameCatalog& catalog = ember::Catalog();
	std::size_t floors = 0;
	for (int stage = 0; stage < roster::StageCount(); ++stage) {
		const roster::Stage* entry = roster::StageAt(stage);
		floors += 1 + (entry->floors > 1 ? static_cast<std::size_t>(entry->floors) : 0);
	}
	const std::vector<std::int64_t>& choices = catalog::VersusStageChoices();
	CHECK(choices.size() == floors);
	CHECK(roster::StageFloorOf(choices.front())->floors == Floors::All()); // the default
	CHECK(roster::StageFloorOf(choices.front())->stage != roster::StageIdOf("TRN")); // a fresh pick is not on the Training stage
	for (const std::int64_t choice : choices) {
		CAPTURE(choice);
		CHECK(catalog.validStage(choice));
		CHECK(catalog.resolveStage(static_cast<int>(choice), 7, {}, nullptr, {}) == choice);
		CHECK_FALSE(catalog::StageName(choice).empty());
	}
	CHECK(catalog.validStage(roster::StageChoice(roster::StageIdOf("TRN"), Floors::All()))); // the Training stage is offered too
	CHECK_FALSE(catalog.validStage(roster::StageIdOf("UWZ") * roster::kFloorSlots)); // no fixed floor on a one-floor stage
	CHECK(catalog.resolveStage(-5, 0, {}, nullptr, {}) == choices.front());
	const int mishima = roster::StageIdOf("MSR");
	CHECK(catalog::StageName(roster::StageChoice(mishima, Floors::Fixed(2))) == "Mishima Estate, floor 3");
	CHECK(catalog::StageName(roster::StageChoice(mishima, Floors::All())) == "Mishima Estate");
	CHECK(catalog::StageName(roster::StageChoice(roster::StageIdOf("UWZ"), Floors::All())) == "Urban War Zone");
}

TEST_CASE("Random resolves to every stage but Training, on all its floors")
{
	const ember::GameCatalog& catalog = ember::Catalog();
	std::set<std::int64_t> landed;
	for (std::uint32_t roll = 0; roll < 1000; ++roll) {
		const int stage = catalog.resolveStage(static_cast<int>(catalog::kRandomStage), roll, {}, nullptr, {});
		CHECK(catalog.validStage(stage));
		CHECK(roster::StageFloorOf(stage)->floors == roster::Floors::All());
		landed.insert(stage);
	}
	int pool = 0;
	for (int stage = 0; stage < roster::StageCount(); ++stage)
		if (roster::StageAt(stage)->kind != roster::StageKind::Training) ++pool;
	CHECK(landed.size() == static_cast<std::size_t>(pool));
	const std::int64_t training = roster::StageChoice(roster::StageIdOf("TRN"), roster::Floors::All());
	for (std::uint32_t roll = 0; roll <= static_cast<std::uint32_t>(pool) * 2; ++roll)
		CHECK(catalog.resolveStage(static_cast<int>(catalog::kRandomStage), roll, {}, nullptr, {}) != training);
}

TEST_CASE("the table rules are the ones SFxT's Versus plays")
{
	CHECK(ember::PlayableRoundCount(1));
	CHECK(ember::PlayableRoundCount(7));
	CHECK_FALSE(ember::PlayableRoundCount(99));
	CHECK(ember::PlayableRoundTime(99));
	CHECK_FALSE(ember::PlayableRoundTime(300));
}

TEST_CASE("the identity is SFxT Ember's own, with nobody else's hosts or repositories")
{
	const ember::ProductIdentity& product = ember::Product();
	CHECK(std::string(product.branding.productName) == "SFxT Ember");
	CHECK(std::string(product.roomGame) == "sfxt");
	CHECK(std::string(product.stableRepo) == "Ember-Netplay-Org/SFXT-Ember-Netplay"); // tests/launcher/updates_test.cxx
	CHECK(std::string(product.nightlyRepo).empty());
	CHECK(std::string(product.roomLinkPrefix) == "https://embernetplay.link/x#");
	CHECK(std::string(product.accountService) == SFXT_TEST_ACCOUNT_SERVICE);
	CHECK(product.links == nullptr);
	CHECK(product.gameService == ember::GameService::Own);
	CHECK(product.branding.markSize == 128);
	CHECK(Lower(product.appDataFolder) == "sfxtember");
	const std::vector<std::string> names = {product.branding.productName, product.branding.shortName, product.branding.gameName,
		product.urlScheme, product.roomGame, product.roomLinkPrefix, product.stableRepo, product.nightlyRepo,
		product.releaseZipPrefix, product.replayFiles, Lower(product.appDataFolder), Lower(product.objectStem),
		Lower(product.launcherInstancePrefix), Lower(product.gameModule), Lower(product.gameExe), Lower(product.gameLog),
		Lower(product.launcherExe), Lower(product.updaterExe), Lower(product.discordExe), product.steam.appId};
	for (const std::string& name : names) {
		CAPTURE(name);
		CHECK(Lower(name).find("fraccie") == std::string::npos);
		CHECK(Lower(name).find("sf4e") == std::string::npos);
		CHECK(Lower(name).find("sfve") == std::string::npos);
	}
	for (const ember::LocaleOverlay* overlay = product.localeOverlays; overlay->tag; ++overlay)
		CHECK(Lower(overlay->po).find("fraccie") == std::string::npos);
}

TEST_CASE("friends live on the account service the build names, and rooms, rankings and points on SFxT's own bridge")
{
	// A player build names SF4 Ember's production bridge (cmake/ember-library EMBER_ACCOUNT_SERVICE), as SFV Ember's does;
	// an empty one keeps every request on SFxT's bridge.
	CHECK(ember::SeparateAccount() == !std::string(SFXT_TEST_ACCOUNT_SERVICE).empty());
	using sf4e::netplay::Ask;
	using sf4e::netplay::Service;
	for (const Ask ask : {Ask::FriendsSync, Ask::FriendsAction, Ask::FriendCard, Ask::RequestCard, Ask::CodeCard, Ask::CodeSearch})
		CHECK(sf4e::netplay::ServiceOf(ask) == Service::Account);
	for (const Ask ask : {Ask::NameSearch, Ask::MemberCard, Ask::RoomTicket, Ask::OwnCard, Ask::OwnPoints})
		CHECK(sf4e::netplay::ServiceOf(ask) == Service::Game);
}

TEST_CASE("the ranks are the game's Battle Classes, one per band, D lowest and Grand Master highest")
{
	const ember::Branding& branding = ember::Product().branding;
	REQUIRE(branding.rankingClasses == ranks::kBattleClasses);
	// The bridge's band n is the game's class n, in the order of the game's own class table (CLASS_D .. CLASS_GM).
	const char* const names[] = {"D", "D+", "C", "C+", "B", "B+", "A", "A+", "Master", "Grand Master"};
	const char* const emblems[] = {"class_icon_d.dds", "class_icon_dplus.dds", "class_icon_c.dds", "class_icon_cplus.dds",
		"class_icon_b.dds", "class_icon_bplus.dds", "class_icon_a.dds", "class_icon_aplus.dds", "class_icon_master.dds",
		"class_icon_gm.dds"};
	sf4e::loc::SetActive(sf4e::loc::ResolveLocale("en", "", {}));
	for (std::uint8_t band = 1; band <= ember::RankingClassCount; ++band) {
		CAPTURE(int(band));
		CHECK(sf4e::ui::ClassName(band) == names[band - 1]);
		CHECK(std::string(branding.rankingClasses[band - 1].emblem) == emblems[band - 1]);
		CHECK(ranks::ClassOfEmblem(emblems[band - 1]) == band - 1);
	}
	CHECK(sf4e::ui::ClassShort(10) == "GM");
	CHECK(sf4e::ui::ClassShort(9) == "M");
	CHECK(sf4e::ui::ClassShort(6) == "B+");
	// No band is no class, and none past the ten.
	CHECK(sf4e::ui::ClassName(0).empty());
	CHECK(sf4e::ui::ClassName(11).empty());
	// Only the ten emblems are asked of the game's archive: USF4's names or anything else are none.
	CHECK(ranks::ClassOfEmblem("class_B.dds") == -1);
	CHECK(ranks::ClassOfEmblem("") == -1);
	// The names are the table's: the game is not read for them.
	CHECK(branding.rankingClassName == nullptr);
}

TEST_CASE("Ember's account points are AP in SFxT, never the game's BP, in every language")
{
	std::string error;
	REQUIRE(sf4e::loc::testing::LayerOverlays(ember::Product().localeOverlays, error));
	for (const char* language : {"en", "ja", "de", "fr"}) {
		CAPTURE(language);
		sf4e::loc::SetActive(sf4e::loc::ResolveLocale(language, "", {}));
		CHECK(std::string(sf4e::loc::T("points.account_label")) == "AP");
	}
	sf4e::loc::SetActive(sf4e::loc::ResolveLocale("en", "", {}));
}

TEST_CASE("the pick file round-trips a pick by the game's codes")
{
	StoredPicks stored;
	stored.pick.team = Team(roster::FighterIdOf("KAZ"), roster::FighterIdOf("NIN"));
	stored.pick.team.point.costume = 2;
	stored.pick.team.point.colour = 3;
	stored.pick.team.partner.colour = 4;
	stored.pick.stage = roster::StageChoice(roster::StageIdOf("JUR"), roster::Floors::Fixed(1));
	const nlohmann::json text = PickJson(stored);
	CHECK(text.dump().find("\"KAZ\"") != std::string::npos);
	CHECK(text.dump().find("\"JUR\"") != std::string::npos);
	CHECK(PickFromJson(text).pick == stored.pick);
}

TEST_CASE("the pick file is fitted where it is not a valid team")
{
	const PlayerPick fallback = PickFromJson(nlohmann::json("not json")).pick;
	CHECK(picks::ValidTeam(fallback.team));
	CHECK(fallback.stage == catalog::VersusStageChoices().front());
	const PlayerPick twice = PickFromJson(nlohmann::json::parse(R"({"point":{"fighter":"RYU"},"partner":{"fighter":"RYU"},"stage":{"code":"TRN"}})")).pick;
	CHECK(picks::ValidTeam(twice.team));
	CHECK(twice.team.point.id == roster::FighterIdOf("RYU"));
	CHECK(twice.team.partner.id != twice.team.point.id);
	CHECK(twice.stage == roster::StageChoice(roster::StageIdOf("TRN"), roster::Floors::All()));
	const PlayerPick unknown = PickFromJson(nlohmann::json::parse(R"({"point":{"fighter":"XXX","costume":9},"partner":{"fighter":"KEN","colour":-3}})")).pick;
	CHECK(picks::ValidTeam(unknown.team));
	CHECK(unknown.team.partner.id == roster::FighterIdOf("KEN"));
	CHECK(unknown.team.partner.colour == 0);
}

namespace {
// A settings folder of its own under the temporary folder, emptied first.
std::filesystem::path FreshSettingsFolder(const char* name)
{
	const std::filesystem::path folder = std::filesystem::temp_directory_path() / name;
	std::error_code error;
	std::filesystem::remove_all(folder, error);
	std::filesystem::create_directories(folder, error);
	return folder;
}
} // namespace

TEST_CASE("the player's name is the profile's display name in Ember's settings, as the library saves it")
{
	const sf4e::netplay::SettingsStore store(FreshSettingsFolder("sfxt-shell-player-name").wstring());
	CHECK(SavedDisplayName(store).empty()); // a first start: no name yet
	std::string error;
	REQUIRE(store.SaveLauncher({{"displayName", "player1"}, {"inputDelay", 2}}, error));
	CHECK(SavedDisplayName(store) == "player1");
	const sf4e::netplay::SettingsStore unreadable(L"");
	CHECK(SavedDisplayName(unreadable).empty());
}

TEST_CASE("a fresh player gets a name of their own, saved at the first start and kept after")
{
	// "Player-" and four digits from the random number, nothing else: nothing of the machine's.
	CHECK(FreshPlayerName(7) == "Player-0007");
	CHECK(FreshPlayerName(1234567) == "Player-4567");
	const auto shaped = [](const std::string& name) {
		return name.size() == 11 && name.rfind("Player-", 0) == 0 &&
		       std::all_of(name.begin() + 7, name.end(), [](char c) { return c >= '0' && c <= '9'; });
	};
	// Two players' fresh settings folders: each first start makes a name and saves it as the displayName (the existing
	// launcher view, merged), and each later start reads that same name back, making no other. The first folder has no
	// settings file at all; the second has the launcher's own settings already.
	struct Fresh { const char* folder; bool launcherSettings; };
	for (const Fresh fresh : {Fresh{"sfxt-shell-fresh-name-1", false}, Fresh{"sfxt-shell-fresh-name-2", true}}) {
		const sf4e::netplay::SettingsStore store(FreshSettingsFolder(fresh.folder).wstring());
		std::string error;
		if (fresh.launcherSettings) REQUIRE(store.SaveLauncher({{"inputDelay", 1}}, error));
		int saves = 0;
		const auto save = [&](const nlohmann::json& snapshot, std::string& why) {
			++saves;
			return sfxte::settings::SaveLauncherNow(store, snapshot, why);
		};
		const std::string first = SettledName(store, save);
		CHECK(shaped(first));
		CHECK(saves == 1);
		CHECK(SavedDisplayName(store) == first);
		CHECK(SettledName(store, save) == first); // the next start
		CHECK(SettledName(store, save) == first);
		CHECK(saves == 1);
		nlohmann::json launcher;
		REQUIRE(store.LoadLauncher(launcher, error));
		CHECK(launcher.value("inputDelay", 0) == (fresh.launcherSettings ? 1 : 0)); // the merge kept what was there
	}
	// A renamed player keeps their own name.
	const sf4e::netplay::SettingsStore renamed(FreshSettingsFolder("sfxt-shell-fresh-name-3").wstring());
	std::string error;
	REQUIRE(renamed.SaveLauncher({{"displayName", "player1"}}, error));
	const auto nothingToSave = [](const nlohmann::json&, std::string&) {
		FAIL("nothing to save");
		return false;
	};
	CHECK(SettledName(renamed, nothingToSave) == "player1");
	// Settings that cannot be read: a name for this start, nothing written over them.
	const sf4e::netplay::SettingsStore unreadable(L"");
	CHECK(shaped(SettledName(unreadable, nothingToSave)));
}

TEST_CASE("xlive.dll reads the player's name as the sidecar's export copies it, cut to its buffer")
{
	// A test copy's name (a lab build's SFXT_NAME, through the sidecar's layer) comes first, and the name is read once per
	// process: this is the process's first ask.
	UseTestName("player2");
	CHECK(TestCopy());
	CHECK(PlayerName() == "player2");
	char name[16] = {};
	CHECK(CopyPlayerName(name, sizeof name) == 7);
	CHECK(std::string(name) == "player2");
	char shortName[4] = {};
	CHECK(CopyPlayerName(shortName, sizeof shortName) == 3);
	CHECK(std::string(shortName) == "pla");
	CHECK(CopyPlayerName(nullptr, 0) == 0);
}

TEST_CASE("lab menu press flag requires SFXT_PRESS=1, validates MenuInput masks and defaults disabled")
{
	using sf4e::ui::MenuInput;
	namespace dev = sfxt::devlaunch;

	CHECK(SidecarLayer{}.menuPress == nullptr);
	CHECK(dev::PressSwitchEnabled("1"));
	CHECK_FALSE(dev::PressSwitchEnabled(nullptr));
	CHECK_FALSE(dev::PressSwitchEnabled(""));
	CHECK_FALSE(dev::PressSwitchEnabled("0"));
	CHECK_FALSE(dev::PressSwitchEnabled("2"));
	CHECK_FALSE(dev::PressSwitchEnabled("true"));

	constexpr unsigned kAllMenuBits = MenuInput::Up | MenuInput::Down | MenuInput::Left | MenuInput::Right |
		MenuInput::Select | MenuInput::Back | MenuInput::Start | MenuInput::Fighter | MenuInput::Options |
		MenuInput::Chat | MenuInput::Leave | MenuInput::PrevTab | MenuInput::NextTab | MenuInput::Describe;
	CHECK(dev::kMenuPressMask == kAllMenuBits);

	CHECK(dev::ParseMenuPressMask("8") == static_cast<unsigned>(MenuInput::Right));
	CHECK(dev::ParseMenuPressMask("10") == static_cast<unsigned>(MenuInput::Select));
	CHECK(dev::ParseMenuPressMask("20") == static_cast<unsigned>(MenuInput::Back));
	CHECK(dev::ParseMenuPressMask("  0x20\r\n") == static_cast<unsigned>(MenuInput::Back));
	CHECK(dev::ParseMenuPressMask("0X18") == static_cast<unsigned>(MenuInput::Right | MenuInput::Select));
	CHECK(dev::ParseMenuPressMask("3fff") == dev::kMenuPressMask);

	CHECK_FALSE(dev::ParseMenuPressMask("").has_value());
	CHECK_FALSE(dev::ParseMenuPressMask("   ").has_value());
	CHECK_FALSE(dev::ParseMenuPressMask("0").has_value());
	CHECK_FALSE(dev::ParseMenuPressMask("0x").has_value());
	CHECK_FALSE(dev::ParseMenuPressMask("-10").has_value());
	CHECK_FALSE(dev::ParseMenuPressMask("10xyz").has_value());
	CHECK_FALSE(dev::ParseMenuPressMask("4000").has_value());
	CHECK_FALSE(dev::ParseMenuPressMask("10000").has_value());
	CHECK_FALSE(dev::ParseMenuPressMask("100000000").has_value());

	CHECK(dev::ParseHexMask("0") == 0u);
	CHECK(dev::ParseHexMask("0x4000\n") == 0x4000u);
	CHECK_FALSE(dev::ParseHexMask("4000 junk").has_value());
}
