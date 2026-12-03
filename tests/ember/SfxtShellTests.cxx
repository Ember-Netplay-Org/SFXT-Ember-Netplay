// SFxT Ember's shell side (src/ember): the catalog Ember's shared code checks picks and stages with (every roster fighter,
// the codec through its callbacks, the stages packed with their floors, the table rules), SFxT Ember's identity (its own
// names, no host or repository of anyone else's), the Random stage's roll, and the pick store's file (a round trip, and
// what it fits).
#include <doctest/doctest.h>

#include "ember/SfxtCatalog.hxx"
#include "ember/SfxtPick.hxx"
#include "ember/SfxtPickStore.hxx"
#include "ember/SfxtRoster.hxx"

#include "common/GameCatalog.hxx"
#include "common/ProductIdentity.hxx"
#include "common/SelectionPick.hxx"
#include "common/StageCatalog.hxx" // selection::RandomPool, which resolveStage takes

#include <algorithm>
#include <cwctype>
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

TEST_CASE("the catalog is usable and holds the whole roster")
{
	const ember::GameCatalog& catalog = ember::Catalog();
	CHECK(ember::Usable(catalog));
	CHECK(catalog.fighterCount == 55);
	CHECK(catalog.fighterCount == roster::FighterCount());
	CHECK(catalog.ultraChoices == catalog.fighterCount); // the partner rides in `ultra`
	CHECK(catalog.costumeLimit == roster::kMaxCostumes);
	CHECK(catalog.colorLimit == roster::kColours);
	CHECK_FALSE(catalog.editions);
	CHECK_FALSE(catalog.rematchInPlace);
	CHECK_FALSE(catalog.stagesCanBeMissing);
	CHECK(catalog.randomStage == catalog::kRandomStage);
	CHECK_FALSE(catalog.validStage(catalog::kRandomStage)); // resolved before it is sent
	std::set<int> order;
	for (const int id : ember::RosterOrder()) order.insert(id);
	CHECK(order.size() == static_cast<std::size_t>(catalog.fighterCount));
	for (const int showcase : catalog.showcaseFighters) CHECK(ember::ValidFighter(showcase));
	// The shared Profile page names a main the player has not chosen (-1) through the catalog all the same.
	CHECK(std::string(catalog.fighterName(-1)) == "None");
	CHECK(catalog.costumeCount(-1) == 0);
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
	gems.handicap = 2;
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
			team.partner.colour = (partner * 3) % roster::kColours;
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

TEST_CASE("Versus stages are packed with their floors")
{
	const ember::GameCatalog& catalog = ember::Catalog();
	std::size_t floors = 0;
	for (int stage = 0; stage < roster::StageCount(); ++stage)
		if (roster::StageAt(stage)->versus) floors += static_cast<std::size_t>(roster::StageAt(stage)->floors);
	const std::vector<std::int64_t>& choices = catalog::VersusStageChoices();
	CHECK(choices.size() == floors);
	for (const std::int64_t choice : choices) {
		CAPTURE(choice);
		CHECK(catalog.validStage(choice));
		CHECK(catalog.resolveStage(static_cast<int>(choice), 7, {}, nullptr, {}) == choice);
		CHECK_FALSE(catalog::StageName(choice).empty());
	}
	CHECK_FALSE(catalog.validStage(roster::StageChoice(roster::StageIdOf("TRN"), 0))); // Training is not a Versus stage
	CHECK(catalog.resolveStage(-5, 0, {}, nullptr, {}) == choices.front());
	const int mishima = roster::StageIdOf("MSR");
	CHECK(catalog::StageName(roster::StageChoice(mishima, 2)) == "Mishima Estate, floor 3");
	CHECK(catalog::StageName(roster::StageChoice(roster::StageIdOf("UWZ"), 0)) == "Urban War Zone");
}

TEST_CASE("Random resolves to every Versus stage and each of its floors, never to Training")
{
	const ember::GameCatalog& catalog = ember::Catalog();
	std::set<std::int64_t> landed;
	for (std::uint32_t roll = 0; roll < 1000; ++roll) {
		const int stage = catalog.resolveStage(static_cast<int>(catalog::kRandomStage), roll, {}, nullptr, {});
		CHECK(catalog.validStage(stage));
		landed.insert(stage);
	}
	CHECK(landed.size() == catalog::VersusStageChoices().size());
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
	CHECK(std::string(product.stableRepo).empty());
	CHECK(std::string(product.nightlyRepo).empty());
	CHECK(std::string(product.roomLinkPrefix).empty());
	CHECK(product.accountService == nullptr);
	CHECK(product.links == nullptr);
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

TEST_CASE("the pick file round-trips a pick by the game's codes")
{
	StoredPicks stored;
	stored.pick.team = Team(roster::FighterIdOf("KAZ"), roster::FighterIdOf("NIN"));
	stored.pick.team.point.costume = 2;
	stored.pick.team.point.colour = 17;
	stored.pick.team.partner.colour = 4;
	stored.pick.stage = roster::StageChoice(roster::StageIdOf("JUR"), 1);
	const std::string text = PickJson(stored);
	CHECK(text.find("\"KAZ\"") != std::string::npos);
	CHECK(text.find("\"JUR\"") != std::string::npos);
	CHECK(PickFromJson(text).pick == stored.pick);
}

TEST_CASE("the pick file is fitted where it is not a valid team")
{
	const PlayerPick fallback = PickFromJson("not json").pick;
	CHECK(picks::ValidTeam(fallback.team));
	CHECK(fallback.stage == catalog::VersusStageChoices().front());
	const PlayerPick twice = PickFromJson(R"({"point":{"fighter":"RYU"},"partner":{"fighter":"RYU"},"stage":{"code":"TRN"}})").pick;
	CHECK(picks::ValidTeam(twice.team));
	CHECK(twice.team.point.id == roster::FighterIdOf("RYU"));
	CHECK(twice.team.partner.id != twice.team.point.id);
	CHECK(twice.stage == catalog::VersusStageChoices().front());
	const PlayerPick unknown = PickFromJson(R"({"point":{"fighter":"XXX","costume":9},"partner":{"fighter":"KEN","colour":-3}})").pick;
	CHECK(picks::ValidTeam(unknown.team));
	CHECK(unknown.team.partner.id == roster::FighterIdOf("KEN"));
	CHECK(unknown.team.partner.colour == 0);
}
