// Which cockpit the rollback HUD resync follows (Sidecar.cxx HudChangeHook, B162).
//
// The sidecar adopts a battle's cockpit at its first life-bar swap and forgets it when it starts its next stepped
// battle (Update's battle reset). An offline battle runs past the sidecar (Update hands it straight to the game) and
// never reaches that reset, so a cockpit adopted there outlived its battle: the next offline battle's first swap read
// the freed one (SFXT-15, beta 12). Only a battle the sidecar steps follows its cockpit; any other drops it.
// Header-only, no Windows or game includes.
#pragma once

namespace sfxt::net {

enum class HudSwap {
	Pass,   // not the followed cockpit: the game swaps it as usual, and the sidecar never reads it
	Adopt,  // this swap adopted the cockpit (take its cache as the battle's base), then follow it
	Follow, // the followed cockpit
};

// A life-bar swap of `swapped` while the sidecar does (`stepped`) or does not step the battle. Updates `followed`.
template <typename Cockpit>
HudSwap ClassifyHudSwap(Cockpit*& followed, Cockpit* swapped, bool stepped) {
	if (!stepped) {
		followed = nullptr;
		return HudSwap::Pass;
	}
	if (!followed) {
		followed = swapped;
		return HudSwap::Adopt;
	}
	return swapped == followed ? HudSwap::Follow : HudSwap::Pass;
}

} // namespace sfxt::net
