// The links SFxT Ember's launcher takes from the browser (LauncherLinks.hxx): the ember-sfxt:// scheme's room, tournament
// match, public room and Discord connect links, and nothing else (another product's scheme, a replay link, a pasted
// short link). The parsers are the library's; this pins that SFxT's scheme reaches them and its missing replays stay none.
#include "LauncherLinks.hxx"
#include "test_support.hxx"

#include <string>

using sfxt::launcherlinks::Kind;
using sfxt::launcherlinks::Read;

namespace {

const std::string kBridge = "brg_0dbc0598-2312-4ce3-9df8-e160330565e6";
const std::string kMatch = "emt_6f1c0d2a-6a9c-4f30-9c5e-0d8f4f0b9a12";
const std::string kRoom = "0123456789abcdef0123456789abcdef";

void TheSchemeOfSfxtReachesTheParsers() {
	const auto room = Read("ember-sfxt://join/7K3M-0X1R-T9PZ");
	CHECK(room.room == "7K3M0X1RT9PZ" && std::string(Kind(room)) == "room link");
	const auto match = Read("ember-sfxt://tournament/open?bridge=" + kBridge + "&match=" + kMatch);
	CHECK(match.match.Valid() && match.match.matchId == kMatch && std::string(Kind(match)) == "tournament match link");
	const auto publicRoom = Read("ember-sfxt://room/open?bridge=" + kBridge + "&room=" + kRoom);
	CHECK(publicRoom.publicRoom.Valid() && publicRoom.publicRoom.roomId == kRoom && std::string(Kind(publicRoom)) == "public room link");
	const auto connect = Read("ember-sfxt://discord/connect?bridge=" + kBridge);
	CHECK(connect.connectBridge == kBridge && std::string(Kind(connect)) == "Discord connect link");
}

void AnythingElseIsNoLink() {
	// SF4 Ember's and SFV Ember's schemes are theirs, and the launcher registers only its own.
	for (const char* uri : {"", "ember://join/7K3M-0X1R-T9PZ", "ember-sfv://join/7K3M-0X1R-T9PZ", "ember-sfxt://join/", "ember-sfxt://unknown/x",
			"ember-sfxt://join/7K3M-0X1R-T9PZ?x=1", "https://example.com/j#7K3M-0X1R-T9PZ"}) {
		const auto link = Read(uri);
		CHECK(link.Empty() && std::string(Kind(link)) == "no link");
	}
	// SFxT has no replays: a replay link names no file.
	CHECK(Read("ember-sfxt://replay/open?file=a.emberreplay").Empty());
}

} // namespace

int main() {
	TheSchemeOfSfxtReachesTheParsers();
	AnythingElseIsNoLink();
	return 0;
}
