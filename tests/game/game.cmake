# The rollback core's game-facing half (src/game, cmake/sfxt_60_game.cmake): address tables, hooks and patches over
# synthetic memory, with no game. Rung R0 of docs/design/EMBER_ROLLBACK_CORE.md section 7 is tools/check_addresses.py,
# which checks the real tables against the real exes.
sfxt_add_unit_test(NAME SfxtGameCodePatch LABELS unit SOURCES code_patch_test.cxx LIBS sfxt_game STD 20 TIMEOUT 15)
# R25 (game/battle/BattlePatches): the projectile camera clamp's site found at install (netplay is refused without it),
# jumped over for a netplay battle and put back after it.
sfxt_add_unit_test(NAME SfxtGameBattlePatches LABELS unit SOURCES battle_patches_test.cxx LIBS sfxt_game STD 20 TIMEOUT 15)
sfxt_add_unit_test(NAME SfxtGameHookSet LABELS unit SOURCES hook_set_test.cxx LIBS sfxt_game STD 20 TIMEOUT 30)
sfxt_add_unit_test(NAME SfxtGameBattleAddresses LABELS unit SOURCES battle_addresses_test.cxx LIBS sfxt_game STD 20 TIMEOUT 15)
sfxt_add_unit_test(NAME SfxtGameBattleDriver LABELS unit SOURCES battle_driver_test.cxx LIBS sfxt_game STD 20 TIMEOUT 30)
# The frame end's owner (FrameLimiter): the client's period for one frame, restored after it; a display change wins; a
# lost device reports nothing applied.
sfxt_add_unit_test(NAME SfxtGameFrameLimiter LABELS unit SOURCES frame_limiter_test.cxx LIBS sfxt_game STD 20 TIMEOUT 30)
# The one owner of the game folder in the game's process (game/ModulePlace GameFolder): the running exe's own folder.
sfxt_add_unit_test(NAME SfxtGameFolder LABELS unit SOURCES game_folder_test.cxx LIBS sfxt_game STD 20 TIMEOUT 15)
# The player's per-character voice in the save's options (game/VoiceOptions): the per-chara vector read by chara place.
sfxt_add_unit_test(NAME SfxtGameVoiceOptions LABELS unit SOURCES voice_options_test.cxx LIBS sfxt_game STD 20 TIMEOUT 15)
