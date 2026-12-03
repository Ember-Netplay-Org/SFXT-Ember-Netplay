# The in-game lab in the sidecar (src/lab/SyncTestLab, docs/design/EMBER_ROLLBACK_INGAME.md): with SFXT_LAB on (a
# developer build, the default on this branch) the sidecar links sfxt_lab and, when SFXT_SYNCTEST is set, hands every lab
# battle to the rollback core instead of its own netcode (src/sfxt/Sidecar.cxx, ChooseBattleOwner). A player build turns
# it off and links none of it.
option(SFXT_LAB "Link the rollback core's in-game lab into the sidecar (developer builds)" ON)
if(SFXT_LAB)
    target_link_libraries(SfxtSidecar PRIVATE sfxt_lab)
    target_compile_definitions(SfxtSidecar PRIVATE SFXT_WITH_LAB=1)
endif()
