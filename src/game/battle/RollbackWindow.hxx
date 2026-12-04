#pragma once

// How far back a load can put the battle: the one definition the game side of the core sizes everything by (the
// review's "rollback reach in three places": GameBattle's reach, the effects' window, the memento rings' depth). The
// netplay layer cannot include this file; GameBattle.cxx, which sees both, asserts that GGPO's prediction limit and the
// synctest's deepest check agree with kMaxRollbackFrames. Includes: the standard library.

#include <cstdint>

namespace sfxt::game {

// GGPO's GGPO_MAX_PREDICTION_FRAMES and SyncTester::kMaxDistance.
constexpr int kMaxRollbackFrames = 8;
// The saved frames a load can target: GGPO keeps the frame it confirmed last as well.
constexpr int kRollbackReach = kMaxRollbackFrames + 1;
// The frames every rollback-held store keeps (EffectState, VfxBookkeeping, VfxReclaim's hold) and the memento rings'
// least depth: GGPO keeps GGPO_MAX_PREDICTION_FRAMES + 2 states, the synctest kMaxDistance + 2; 16 covers both.
constexpr std::uint32_t kRollbackWindowFrames = 16;
static_assert(kRollbackWindowFrames >= static_cast<std::uint32_t>(kMaxRollbackFrames + 2));

} // namespace sfxt::game
