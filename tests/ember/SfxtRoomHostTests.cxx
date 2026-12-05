// SFxT's public room host (src/roomhost/SfxtHostCatalog.cxx, docs/design/PUBLIC_ROOMS.md): which rooms it serves (an
// "sfxt" room of this version's build family, any game data) and what its listing shows. The catalog it judges picks by
// is the game's own (SfxtShellTests covers it); this links the same adapter.
#include <doctest/doctest.h>

#include "ember/SfxtRoomBuild.hxx"

#include "common/GameCatalog.hxx"

#include "RoomHost.hxx" // the library's server/roomhost

#include <string>

using namespace sfxte;
using sf4e::roomhost::Config;
using sf4e::roomhost::PrepareCatalog;

namespace {

Config Room(std::string game, std::string build)
{
	Config config;
	config.game = std::move(game);
	config.buildId = std::move(build);
	return config;
}

// PrepareCatalog's answer: "" when the host serves the room, else the reason it closes with.
std::string Refusal(const Config& config)
{
	std::string reason;
	return PrepareCatalog(config, reason) ? std::string() : reason;
}

} // namespace

TEST_CASE("a build id is this version's family and the game data's 16 hex digits")
{
	const std::string family(room::kBuildFamily);
	CHECK(family == std::string("sfxt/") + SFXT_EMBER_VERSION + "/");
	CHECK(room::BuildId(0x0123456789abcdefull) == family + "0123456789abcdef");
	CHECK(room::BuildId(0x2a) == family + "000000000000002a");
	CHECK(room::InBuildFamily(room::BuildId(0xfedcba9876543210ull)));
	CHECK_FALSE(room::InBuildFamily(family));
	CHECK_FALSE(room::InBuildFamily(family + "0123456789abcde"));     // a digit short
	CHECK_FALSE(room::InBuildFamily(family + "0123456789abcdef0"));   // one too many
	CHECK_FALSE(room::InBuildFamily(family + "0123456789ABCDEF"));    // upper case is never written
	CHECK_FALSE(room::InBuildFamily(family + "0123456789abcdeg"));
	CHECK_FALSE(room::InBuildFamily("sfxt/0.0.0/0123456789abcdef"));  // another version
	CHECK_FALSE(room::InBuildFamily("usf4/" + room::BuildId(1).substr(5)));
}

TEST_CASE("the host serves an SFxT room of its own version, whatever the game data")
{
	CHECK(Refusal(Room("sfxt", room::BuildId(0x0123456789abcdefull))) == "");
	CHECK(Refusal(Room("sfxt", room::BuildId(0xffffffffffffffffull))) == "");
	CHECK(ember::Usable(ember::Catalog()));
}

TEST_CASE("the host refuses another game's room and another version's")
{
	CHECK(Refusal(Room("usf4", room::BuildId(1))) == "other_game");
	CHECK(Refusal(Room("sfv", room::BuildId(1))) == "other_game");
	CHECK(Refusal(Room("sfxt", "sfxt/0.0.0/0123456789abcdef")) == "other_build");
	CHECK(Refusal(Room("sfxt", std::string(room::kBuildFamily))) == "other_build");
	CHECK(Refusal(Room("sfxt", "")) == "other_build");
}

TEST_CASE("the listing shows each member's shared pick: SFxT Ember's players have no main")
{
	CHECK(sf4e::roomhost::CatalogFaces() == sf4e::roomhost::ListedFaces::Picks);
}
