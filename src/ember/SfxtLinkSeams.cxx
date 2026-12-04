// The library's other one-definition seams, as SFxT Ember answers them until it has each feature: no music tracks (no
// music player) and no selection files of its own in a package (its pictures are not packaged). The desync check is
// SfxtVerification.cxx.
#include "common/MusicCatalog.hxx"
#include "common/SelectionAssetPath.hxx"

#include <string>
#include <vector>

namespace sf4e::music {
const std::vector<Track>& Tracks()
{
	static const std::vector<Track> none;
	return none;
}
} // namespace sf4e::music

namespace sf4e::selection {
bool IsSelectionAssetPath(const std::wstring&)
{
	return false;
}
} // namespace sf4e::selection
