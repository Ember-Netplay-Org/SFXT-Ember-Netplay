# The in-game lab in the sidecar (src/lab/SyncTestLab, docs/design/EMBER_ROLLBACK_INGAME.md): with SFXT_LAB on (a
# developer build: cmake -DSFXT_LAB=ON, as the laptop's sfxt-lab-build.sh configures it) the sidecar links sfxt_lab and,
# when SFXT_SYNCTEST is set, hands every lab battle to the rollback core's lab instead of a room's NetplayBattle (src/sfxt/Sidecar.cxx,
# ChooseBattleOwner). Off by default: nothing a player runs links sfxt_lab.
option(SFXT_LAB "Link the rollback core's in-game lab into the sidecar (developer builds)" OFF)
if(SFXT_LAB)
    target_link_libraries(SfxtSidecar PRIVATE sfxt_lab)
    target_compile_definitions(SfxtSidecar PRIVATE SFXT_WITH_LAB=1)
endif()
