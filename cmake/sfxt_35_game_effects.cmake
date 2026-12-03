# The battle's effect state under rollback (src/game; docs/design/EMBER_EFFECTS_ROLLBACK.md 8 and 9): the Eva pool
# snapshot (EffectState), the deferred Vfx reclaim (VfxReclaim) and the re-simulation actor classifier
# (PresentationActors). Pure code over GameMemory, so the unit tests link it as it is; the hook shims are compiled for
# the game's target only and are installed by the sidecar's frame driver (not yet: design 9).
set(SFXT_GAME_DIR "${SFXT_ROOT}/src/game")
add_library(sfxt_game_effects STATIC
    "${SFXT_GAME_DIR}/EffectState.cxx"
    "${SFXT_GAME_DIR}/VfxReclaim.cxx"
    "${SFXT_GAME_DIR}/PresentationActors.cxx")
target_include_directories(sfxt_game_effects PUBLIC "${SFXT_ROOT}/src")
target_compile_features(sfxt_game_effects PUBLIC cxx_std_17)
