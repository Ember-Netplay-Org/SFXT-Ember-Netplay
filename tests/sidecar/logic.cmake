# The sidecar's pure netplay logic (BUILD_PLAN PL): src/sfxt/net/*.hxx, header-only, so each test builds on its own
# with no Windows, game or GGPO dependency.
function(sfxt_add_net_logic_test name source)
    sfxt_add_unit_test(NAME ${name} LABELS unit SOURCES ${source} STD 17 TIMEOUT 15)
    target_include_directories(${name}Test PRIVATE "${SFXT_ROOT}/src/sfxt")
endfunction()

sfxt_add_net_logic_test(SfxtActorTimers actor_timers_test.cxx)
sfxt_add_net_logic_test(SfxtMotionTracks motion_tracks_test.cxx)
sfxt_add_net_logic_test(SfxtProjectileFacing projectile_facing_test.cxx)
sfxt_add_net_logic_test(SfxtFighterTail fighter_tail_test.cxx)
sfxt_add_net_logic_test(SfxtRngSeeds rng_seeds_test.cxx)
sfxt_add_net_logic_test(SfxtDelayChoice delay_choice_test.cxx)
sfxt_add_net_logic_test(SfxtLogStamp log_stamp_test.cxx)
sfxt_add_net_logic_test(SfxtHudFollow hud_follow_test.cxx)
sfxt_add_net_logic_test(SfxtComponentSpan component_span_test.cxx)
