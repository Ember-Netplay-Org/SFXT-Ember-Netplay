# Ember's own rollback core for SFxT, its game-agnostic half (src/netplay, docs/design/EMBER_ROLLBACK_CORE.md section 4.1):
# the BattleGame seam, the 8-byte GGPO input, the GGPO session with its save pool and checkpoints, and the pacer. It sees
# only the C++ library, ggponet.h and the Ember library's src/common: src/ is not on its own include path, so an include
# of game/, battle/ or ember/ fails to compile here, as does one of the library's session/, ui/ or sf4e/. Its files
# include each other by name; what uses it names them netplay/<file>.
# Later packages add their files from their own cmake/sfxt_<NN>_<name>.cmake (NN above 50) with
#   target_sources(sfxt_netplay PRIVATE ...)
# and so build under the same rule.
set(SFXT_NETPLAY_DIR "${SFXT_ROOT}/src/netplay")
add_library(sfxt_netplay STATIC
    "${SFXT_NETPLAY_DIR}/SavePool.cxx"
    "${SFXT_NETPLAY_DIR}/CheckpointLog.cxx"
    "${SFXT_NETPLAY_DIR}/RollbackSession.cxx"
    "${SFXT_NETPLAY_DIR}/RollbackSessionCallbacks.cxx"
    "${SFXT_NETPLAY_DIR}/RollbackSessionFight.cxx"
    "${SFXT_NETPLAY_DIR}/RollbackSessionWatch.cxx"
    "${SFXT_NETPLAY_DIR}/SessionSeat.cxx"
    "${SFXT_NETPLAY_DIR}/WatcherStreams.cxx"
    "${SFXT_NETPLAY_DIR}/FramePacer.cxx")
target_include_directories(sfxt_netplay PUBLIC "${SFXT_EMBER_ROOT}/src/common" INTERFACE "${SFXT_ROOT}/src")
target_compile_features(sfxt_netplay PUBLIC cxx_std_20)
# The library's own bar for its code: a warning fails the build.
target_compile_options(sfxt_netplay PRIVATE /W4 /WX /permissive-)
# GGPO (the library's patched port). The definitions behind the library's common/ headers (the gate's result policy, the
# rollback diagnostics) are compiled in its neutral set, which is linked without its usage requirements, so none of its
# include folders reach this target.
target_link_libraries(sfxt_netplay PUBLIC ggpo::GGPO PRIVATE $<LINK_ONLY:ember_neutral>)
# __FILE__ starts at the checkout, as in the rest of SFxT.
target_compile_options(sfxt_netplay PRIVATE "/d1trimfile:${SFXT_SOURCE_ROOT}")
