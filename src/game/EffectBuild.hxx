#pragma once

#include <cstdint>

#include "GameMemory.hxx"

// What the effect rollback modules need of one game build, in one table (design 6.2, 7 and 8.g), and the rollback
// window they share. Addresses are at the preferred base 0x400000; the caller rebases the table once.
namespace sfxt::game {

struct EffectBuild {
	const char* name;
	GameAddress evaManager;        // the XG::Eva::EmEffect object (EffectState)
	GameAddress evaManagerVftable; // its vftable, checked by EffectState::Open
	GameAddress decorActorVftable; // XG::SFTK::Battle::Decor::Detail::Actor (PresentationActors)

	EffectBuild Rebased(std::int32_t imageDelta) const {
		const auto delta = static_cast<GameAddress>(imageDelta);
		return {name, evaManager + delta, evaManagerVftable + delta, decorActorVftable + delta};
	}
};
// DecorFx::Detail::Actor (S 0xE3BCBC / C 0xE36C8C) is deliberately not in the table: it simulates (design 8.c).
inline constexpr EffectBuild kSteamEffectBuild{"steam", 0x11D0158, 0xE4CA24, 0xE38C64};
inline constexpr EffectBuild kCommunityEffectBuild{"community", 0x11C9F58, 0xE47884, 0xE33C34};

// The frames a restore can reach. GGPO keeps GGPO_MAX_PREDICTION_FRAMES + 2 = 10 states and the sidecar's lab rolls
// back up to 15 frames; 16 covers both. EffectState keeps this many frames and refuses older ones; VfxReclaim holds a
// death this long.
constexpr std::uint32_t kRollbackWindowFrames = 16;

} // namespace sfxt::game
