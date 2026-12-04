# The cockpit's life bars across a rollback (src/game/battle/HudResync, docs/design/EMBER_ROLLBACK_CORE.md section 5.2),
# added to sfxt_game under the same include rule as the rest of it (cmake/sfxt_60_game.cmake). Its headers name the
# game layer's by their path under src/, which only this file puts on sfxt_game's own include path.
target_sources(sfxt_game PRIVATE "${SFXT_GAME_DIR}/battle/HudResync.cxx" "${SFXT_GAME_DIR}/battle/AnnouncerFollower.cxx")
target_include_directories(sfxt_game PRIVATE "${SFXT_ROOT}/src")
