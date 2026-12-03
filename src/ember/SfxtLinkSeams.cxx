// The library's other one-definition seams, as SFxT Ember answers them until it has each feature: no music tracks (no
// music player), no selection files of its own in a package (its pictures are not packaged), and a desync check with
// nothing to compare (no battle runs under a room yet; M3's SfxtVerification compares the battle's checkpoints).
#include "common/MusicCatalog.hxx"
#include "common/SelectionAssetPath.hxx"
#include "session/BattleVerifier.hxx"

#include <memory>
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

namespace {
// The room client still buffers the remote hashes; with no battle state, nothing is compared or erased.
class NoBattleVerifier final : public sf4e::session::BattleVerifier {
public:
	void OnRemoteSnapshot(sf4e::SessionClient&, const sf4e::SessionProtocol::StateSnapshot&) override {}
	void Step(sf4e::SessionClient&, std::map<int, sf4e::SessionProtocol::BattleHashV2>&) override {}
	void Reset() override {}
};
} // namespace

std::unique_ptr<sf4e::session::BattleVerifier> sf4e::session::MakeBattleVerifier()
{
	return std::make_unique<NoBattleVerifier>();
}
