# The sidecar's pure netplay logic (BUILD_PLAN PL): src/sfxt/net/*.hxx, header-only, so each test builds on its own
# with no Windows, game or GGPO dependency. The worst-rift test also drives Ember's header-only PacingController, the
# one the sidecar paces with (from Ember's src/common).
function(sfxt_add_net_logic_test name source)
    sfxt_add_unit_test(NAME ${name} LABELS unit SOURCES ${source} STD 17 TIMEOUT 15)
    target_include_directories(${name}Test PRIVATE "${SFXT_ROOT}/src/sfxt" "${CMAKE_SOURCE_DIR}/src")
endfunction()

sfxt_add_net_logic_test(SfxtSlotMap slot_map_test.cxx)
sfxt_add_net_logic_test(SfxtPadPack pad_pack_test.cxx)
sfxt_add_net_logic_test(SfxtNetLines net_lines_test.cxx)
sfxt_add_net_logic_test(SfxtDesyncSums desync_sums_test.cxx)
sfxt_add_net_logic_test(SfxtActorTimers actor_timers_test.cxx)
sfxt_add_net_logic_test(SfxtMotionTracks motion_tracks_test.cxx)
sfxt_add_net_logic_test(SfxtProjectileFacing projectile_facing_test.cxx)
sfxt_add_net_logic_test(SfxtFighterTail fighter_tail_test.cxx)
sfxt_add_net_logic_test(SfxtSoundQueueMap sound_queue_map_test.cxx)
sfxt_add_net_logic_test(SfxtFighterLoadout fighter_loadout_test.cxx)
sfxt_add_net_logic_test(SfxtRngSeeds rng_seeds_test.cxx)
sfxt_add_net_logic_test(SfxtDelayChoice delay_choice_test.cxx)
sfxt_add_net_logic_test(SfxtPacingWorstRift worst_rift_test.cxx)
sfxt_add_net_logic_test(SfxtLogStamp log_stamp_test.cxx)
sfxt_add_net_logic_test(SfxtHudFollow hud_follow_test.cxx)
