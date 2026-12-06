# Voices (docs/design/EMBER_VERSUS_RE.md Q7). The game-facing half joins sfxt_game under its rule (Windows and Detours
# only): the player's per-character voice in the loaded save's options (VoiceOptions), read for each seat's payload so
# both machines launch every fighter with the same voice.
target_sources(sfxt_game PRIVATE "${SFXT_GAME_DIR}/VoiceOptions.cxx")
