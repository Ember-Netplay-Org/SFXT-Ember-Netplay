#pragma once

// The room client's desync check for SFxT (SfxtVerification.cxx; the library makes it through
// session/BattleVerifier.hxx's MakeBattleVerifier): what a checkpoint mismatch comes to on this copy. A lab build's forced
// desync is ForcedDesync.hxx.

#include "platform/DesyncReport.hxx"

namespace sfxte::verification {

// What the first mismatch of a battle comes to on this copy: who saw it (the report's title, Seen), and whether the fight
// ends (the desync notice and Battle::Fail). Every copy writes its report down; a watcher's view goes on, since its
// mismatch is a diagnostic only (docs/design/EMBER_SPECTATE.md, "Verification by a watcher"). A forced desync's report
// is a test's, whoever forced it, so it never mixes with field reports.
struct Mismatch {
	sf4e::reports::desync::Seen seen;
	bool endsFight;
};
constexpr Mismatch MismatchOf(bool watching, bool forced)
{
	using sf4e::reports::desync::Seen;
	return {forced ? Seen::Test : watching ? Seen::Watcher : Seen::Fighter, !watching};
}

} // namespace sfxte::verification
