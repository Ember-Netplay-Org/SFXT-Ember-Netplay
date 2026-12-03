# The gameplay hash (src/game/battle, package B3 of docs/design/EMBER_ROLLBACK_CORE.md section 8): the mask table of the
# two scopes and the hash of one save over the engine's memento rings, built into sfxt_game under its rule (Windows and
# Detours only, no library, no netplay/).
target_sources(sfxt_game PRIVATE
    "${SFXT_ROOT}/src/game/battle/HashMasks.cxx"
    "${SFXT_ROOT}/src/game/battle/GameplayHash.cxx")
