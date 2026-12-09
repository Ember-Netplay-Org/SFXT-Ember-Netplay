// The library's other one-definition seams, as SFxT Ember answers them until it has each feature: no music tracks (no
// music player). The desync check is SfxtVerification.cxx, the picture files a package carries SfxtPackageFiles.cxx.
#include "common/MusicCatalog.hxx"

#include <string>
#include <vector>

namespace sf4e::music {
const std::vector<Track>& Tracks()
{
	static const std::vector<Track> none;
	return none;
}
} // namespace sf4e::music
