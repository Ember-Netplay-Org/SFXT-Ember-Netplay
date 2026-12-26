// Custom fighters (src/ember/SfxtRosterLua, SfxtRoster's Adopt; docs/design/EMBER_CUSTOM_FIGHTERS.md): a const.lua's
// `charas` as text, in the forms the game's own file uses; what is refused and with which line; the fighters after the
// built-in roster taken at const.lua's ids, and every list that is refused whole; a custom fighter in a pick. Pure code:
// the const.lua texts are the test's own.
#include <doctest/doctest.h>

#include "ember/SfxtPick.hxx"
#include "ember/SfxtRoster.hxx"
#include "ember/SfxtRosterLua.hxx"

#include <string>
#include <vector>

using namespace sfxte;
using roster::ListedFighter;

namespace {

// The built-in roster before and after a test, whatever it took.
struct BuiltInRoster {
	BuiltInRoster() { roster::ForgetCustom(); }
	~BuiltInRoster() { roster::ForgetCustom(); }
};

// The built-in roster as a const.lua lists it.
std::vector<ListedFighter> BuiltIn()
{
	std::vector<ListedFighter> listed;
	for (int id = 0; id < roster::BuiltInFighterCount(); ++id) {
		const roster::Fighter* fighter = roster::FighterAt(id);
		listed.push_back({fighter->code, fighter->name, fighter->costumes});
	}
	return listed;
}

std::vector<ListedFighter> BuiltInAnd(std::vector<ListedFighter> more)
{
	std::vector<ListedFighter> listed = BuiltIn();
	listed.insert(listed.end(), more.begin(), more.end());
	return listed;
}

// A fighter's entry as the game's const.lua writes one.
std::string Entry(const std::string& code, const std::string& name, int costumes)
{
	return "    {\n        ['code']   = '" + code + "',\n        ['name']   = '" + name +
		"',\n        ['series'] = 'SF',\n        ['vital']  = 1000,\n        ['waist_rate'] = 1.0,\n"
		"        ['comment'] = {\n            ['front_rotate'] = 0,\n            ['front_base_x'] = -0.5,\n        },\n"
		"        ['costume_num'] = " + std::to_string(costumes) + ",\n    },\n";
}

} // namespace

TEST_CASE("charas is read in the forms the game's const.lua uses")
{
	const std::string lua = "-- the game's constants\nversion = 3\nother = { charas = { 1, 2 }, 'x' }\n--[[ a long\ncomment ]]\ncharas = {\n" +
		Entry("RYU", "Ryu", 3) + Entry("KEN", "Ken", 3) + "    { code = \"ZZ9\", costume_num = 1; name = 'It\\'s' }\n}\nfields = { broken (\n";
	const roster::Listing listing = roster::ListedFighters(lua);
	REQUIRE(listing.error == "");
	REQUIRE(listing.fighters.size() == 3);
	CHECK(listing.fighters[0].code == "RYU");
	CHECK(listing.fighters[0].name == "Ryu");
	CHECK(listing.fighters[0].costumes == 3);
	CHECK(listing.fighters[1].code == "KEN");
	// Bare keys, double quotes, `;` between entries, an escaped quote, no comma after the last entry; and nothing after
	// the table is read.
	CHECK(listing.fighters[2].code == "ZZ9");
	CHECK(listing.fighters[2].name == "It's");
	CHECK(listing.fighters[2].costumes == 1);
}

TEST_CASE("a fighter's name may be missing; its code and costume count may not")
{
	CHECK(roster::ListedFighters("charas = { { code = 'ABC', costume_num = 2 } }").fighters.at(0).name == "");
	CHECK(roster::ListedFighters("charas = { { name = 'A', costume_num = 2 } }").error == "charas[0]: missing or wrong code");
	CHECK(roster::ListedFighters("charas = { { code = 7, costume_num = 2 } }").error == "charas[0]: missing or wrong code");
	CHECK(roster::ListedFighters("charas = { { code = 'ABC' } }").error == "charas[0]: missing or wrong costume_num");
	CHECK(roster::ListedFighters("charas = { { code = 'ABC', costume_num = 2.5 } }").error == "charas[0]: missing or wrong costume_num");
	CHECK(roster::ListedFighters("charas = { { code = 'ABC', costume_num = '2' } }").error == "charas[0]: missing or wrong costume_num");
	// A negative count is read as it is written: the roster refuses it.
	CHECK(roster::ListedFighters("charas = { { code = 'ABC', costume_num = -1 } }").fighters.at(0).costumes == -1);
}

TEST_CASE("text that is no charas table lists nothing and says where it stopped")
{
	const auto error = [](const char* lua) {
		const roster::Listing listing = roster::ListedFighters(lua);
		CHECK(listing.fighters.empty());
		return listing.error;
	};
	CHECK(error("") == "no `charas = {` table");
	CHECK(error("fields = { { charas = { { code = 'ABC', costume_num = 1 } } } }") == "no `charas = {` table");
	CHECK(error("charas = {}") == "charas is not a list of fighters");
	CHECK(error("charas = {\n  'RYU'\n}") == "line 2: charas[0] is not a fighter's table");
	CHECK(error("charas = {\n { code = 'ABC', costume_num = 1 },\n { code = 'ABD', costume_num = 1 + 1 }\n}") == "line 3: cannot read '+ 1 }?}'");
	// What could not be read is shown short and printable: a log line stays one line.
	CHECK(error("charas = { { code = 'ABC', costume_num = a_name_far_longer_than_a_log_line_needs_to_show } }") == "line 1: cannot read a value at 'a_name_far_longer_th...'");
	CHECK(error("\xEF\xBB\xBF" "charas = {}") == "line 1: cannot read '???charas = {}'");
	CHECK(error("charas = {\n { code = 'ABC', costume_num = f(1) }\n}") == "line 2: cannot read a value at 'f'");
	CHECK(error("charas = {\n { code = 'ABC',\n   code = 'ABD', costume_num = 1 }\n}") == "line 3: charas[0] gives code twice");
	CHECK(error("charas = {\n { 'ABC', costume_num = 1 }\n}") == "line 2: charas[0] has a value without a key");
	CHECK(error("charas = {\n { code = 'ABC', costume_num = 1 }\n { code = 'ABD', costume_num = 1 }\n}") == "line 3: expected , or }, found '{'");
	CHECK(error("charas = {\n { code = 'ABC', costume_num = 1 },\n") == "line 3: a table is not closed");
	CHECK(error("charas = {\n { code = 'ABC\n', costume_num = 1 } }") == "line 2: a string is not closed");
	CHECK(error("charas = { { code = 'ABC', costume_num = 1, deep = { { { 1, 2, { 3 } } } } }") == "line 1: a table is not closed");
}

TEST_CASE("comments and nested tables are read over")
{
	const roster::Listing listing = roster::ListedFighters(
		"charas = { -- the fighters\n"
		" { code = 'ABC', --[==[ a ]] inside ]==] costume_num = 3, extra = { 1, 2, { a = nil, b = true, c = -2.5e3, ['d'] = .5 } }, [1] = 'one' },\n"
		"}\n");
	REQUIRE(listing.error == "");
	REQUIRE(listing.fighters.size() == 1);
	CHECK(listing.fighters[0].costumes == 3);
}

TEST_CASE("a const.lua that lists the built-in roster and no more changes nothing")
{
	const BuiltInRoster restore;
	const roster::Adopted adopted = roster::Adopt(BuiltIn());
	CHECK(adopted.custom == 0);
	CHECK(adopted.reason == "");
	CHECK(roster::FighterCount() == roster::BuiltInFighterCount());
	CHECK(std::string(roster::Fingerprint()) == "sfxt-picks/" + std::string(roster::SourceSha256()).substr(0, 16));
}

TEST_CASE("the fighters after the built-in roster are custom fighters at const.lua's ids")
{
	const BuiltInRoster restore;
	const int builtIn = roster::BuiltInFighterCount();
	const roster::Adopted adopted = roster::Adopt(BuiltInAnd({{"ALX", "Alex", 2}, {"ZZ9", "", 1}, {"QQQ", "caf\xC3\xA9", 3}}));
	REQUIRE(adopted.reason == "");
	CHECK(adopted.custom == 3);
	CHECK(roster::FighterCount() == builtIn + 3);
	CHECK(roster::BuiltInFighterCount() == builtIn);

	const roster::Fighter* alex = roster::FighterAt(builtIn);
	REQUIRE(alex);
	CHECK(std::string(alex->code) == "ALX");
	CHECK(std::string(alex->name) == "Alex");
	CHECK(alex->costumes == 2);
	CHECK(alex->custom);
	CHECK(!alex->guest);
	CHECK(roster::FighterIdOf("ALX") == builtIn);
	CHECK(roster::FighterIdOf("ZZ9") == builtIn + 1);
	// A name the shell cannot show is not shown: the code is.
	CHECK(std::string(roster::FighterAt(builtIn + 1)->name) == "ZZ9");
	CHECK(std::string(roster::FighterAt(builtIn + 2)->name) == "QQQ");
	CHECK(roster::FighterAt(builtIn + 3) == nullptr);

	// The built-in fighters are where they were.
	CHECK(roster::FighterIdOf("RYU") == 0);
	CHECK(!roster::FighterAt(0)->custom);
	CHECK(std::string(roster::FighterAt(builtIn - 1)->code) == BuiltIn().back().code);
	// The roster's fingerprint stays the built-in roster's: the game data fingerprint tells the custom fighters apart.
	CHECK(std::string(roster::Fingerprint()) == "sfxt-picks/" + std::string(roster::SourceSha256()).substr(0, 16));

	// A custom fighter is picked like any other: in its costumes, with a built-in partner or a custom one.
	picks::SfxtTeam team;
	team.point = {builtIn, 1, 0};
	team.partner = {0, 0, 0};
	CHECK(picks::ValidPick(picks::ToPick(team)));
	team.partner = {builtIn + 1, 0, 0};
	CHECK(picks::ValidPick(picks::ToPick(team)));
	team.point.costume = 2; // ALX has two
	CHECK(!picks::ValidPick(picks::ToPick(team)));

	roster::ForgetCustom();
	CHECK(roster::FighterCount() == builtIn);
	CHECK(roster::FighterAt(builtIn) == nullptr);
	CHECK(roster::FighterIdOf("ALX") == -1);
	team.point.costume = 1;
	CHECK(!picks::ValidPick(picks::ToPick(team)));
}

TEST_CASE("a list that does not begin with the built-in roster is refused whole")
{
	const BuiltInRoster restore;
	const int builtIn = roster::BuiltInFighterCount();
	const auto refused = [builtIn](std::vector<ListedFighter> listed) {
		const roster::Adopted adopted = roster::Adopt(listed);
		CHECK(adopted.custom == 0);
		CHECK(roster::FighterAt(builtIn) == nullptr);
		return adopted.reason;
	};

	std::vector<ListedFighter> fewer = BuiltIn();
	fewer.pop_back();
	CHECK(refused(fewer) == "const.lua lists " + std::to_string(builtIn - 1) + " fighters, this build's roster has " + std::to_string(builtIn));

	std::vector<ListedFighter> swapped = BuiltInAnd({{"ALX", "Alex", 2}});
	std::swap(swapped[0], swapped[1]);
	CHECK(refused(swapped) == "const.lua's fighter 0 is KEN with 3 costumes, this build's is RYU with 3 costumes");

	std::vector<ListedFighter> recostumed = BuiltInAnd({{"ALX", "Alex", 2}});
	recostumed[2].costumes = 1;
	CHECK(refused(recostumed) == "const.lua's fighter 2 is CNL with 1 costume, this build's is CNL with 3 costumes");

	CHECK(refused(BuiltInAnd({{"ALX", "Alex", 2}, {"ALX", "Alex again", 2}})) == "const.lua lists ALX twice");
	CHECK(refused(BuiltInAnd({{"RYU", "Ryu again", 3}})) == "const.lua lists RYU twice");
	CHECK(refused(BuiltInAnd({{"alx", "Alex", 2}})) == "const.lua's fighter " + std::to_string(builtIn) + " has no three-character code");
	CHECK(refused(BuiltInAnd({{"..\\", "Up", 1}})) == "const.lua's fighter " + std::to_string(builtIn) + " has no three-character code");
	CHECK(refused(BuiltInAnd({{"ALEX", "Alex", 2}})) == "const.lua's fighter " + std::to_string(builtIn) + " has no three-character code");
	CHECK(refused(BuiltInAnd({{"ALX", "Alex", 0}})) == "const.lua's ALX has 0 costumes");
	CHECK(refused(BuiltInAnd({{"ALX", "Alex", 4}})) == "const.lua's ALX has 4 costumes");

	std::vector<ListedFighter> many = BuiltIn();
	for (int i = 0; static_cast<int>(many.size()) <= roster::kMaxFighters; ++i)
		many.push_back({std::string{static_cast<char>('0' + i / 100), static_cast<char>('0' + i / 10 % 10), static_cast<char>('0' + i % 10)}, "", 1});
	CHECK(refused(many) == "const.lua lists 256 fighters, more than the 255 a room can name");
	many.pop_back();
	const roster::Adopted full = roster::Adopt(many);
	CHECK(full.reason == "");
	CHECK(roster::FighterCount() == roster::kMaxFighters);
}

TEST_CASE("the roster does not grow once something has counted it")
{
	const BuiltInRoster restore;
	const int builtIn = roster::FighterCount();
	const roster::Adopted adopted = roster::Adopt(BuiltInAnd({{"ALX", "Alex", 2}}));
	CHECK(adopted.custom == 0);
	CHECK(adopted.reason == "the roster was read before the game's const.lua");
	CHECK(roster::FighterCount() == builtIn);
}

TEST_CASE("a const.lua's text to a roster, end to end")
{
	const BuiltInRoster restore;
	std::string lua = "charas = {\n";
	for (const ListedFighter& fighter : BuiltIn()) lua += Entry(fighter.code, fighter.name, fighter.costumes);
	const roster::Listing stock = roster::ListedFighters(lua + "}\n");
	REQUIRE(stock.error == "");
	CHECK(roster::Adopt(stock.fighters).custom == 0);

	const roster::Listing modded = roster::ListedFighters(lua + Entry("ALX", "Alex", 2) + "}\n");
	REQUIRE(modded.error == "");
	CHECK(roster::Adopt(modded.fighters).custom == 1);
	CHECK(std::string(roster::FighterAt(roster::BuiltInFighterCount())->name) == "Alex");
}
