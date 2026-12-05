// SFxT's public room host catalog (docs/design/PUBLIC_ROOMS.md): the Ember library's room host (server/roomhost) linked
// with SFxT's own catalog (SfxtCatalog.cxx, the one the game's runtime judges picks by) in place of SF4's, and this file
// in place of RoomHostSf4Catalog.cxx. SFxT's rules are compiled in, not exported from the game, so a host judges the
// rooms of the version it was built from: any of that version's build ids (SfxtRoomBuild.hxx's family), whatever game
// data hash follows it.
#include "ember/SfxtRoomBuild.hxx"

#include "common/GameCatalog.hxx"

#include "RoomHost.hxx" // the library's server/roomhost

#include <string>

namespace sf4e { namespace roomhost {

bool PrepareCatalog(const Config& config, std::string& reason)
{
	if (config.game != "sfxt") {
		reason = "other_game";
		return false;
	}
	if (!sfxte::room::InBuildFamily(config.buildId)) {
		reason = "other_build";
		return false;
	}
	if (!ember::Usable(ember::Catalog())) {
		reason = "catalog_invalid";
		return false;
	}
	return true;
}

// SFxT Ember's players have no main yet: the listing shows the pick each member shared in the room, as SFxT Ember's own
// room does (its Branding::roomFacesArePicks).
ListedFaces CatalogFaces() { return ListedFaces::Picks; }

} } // namespace sf4e::roomhost
