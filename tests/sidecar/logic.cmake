# The sidecar's plain logic: header-only rules (src/sfxt/LogStamp.hxx, src/sfxt/net/VoiceLanguage.hxx,
# src/sfxt/CrashNote.hxx), so each test builds on its own with no Windows, game or GGPO dependency.
function(sfxt_add_net_logic_test name source)
    sfxt_add_unit_test(NAME ${name} LABELS unit SOURCES ${source} STD 17 TIMEOUT 15)
    target_include_directories(${name}Test PRIVATE "${SFXT_ROOT}/src/sfxt")
endfunction()

sfxt_add_net_logic_test(SfxtLogStamp log_stamp_test.cxx)
sfxt_add_net_logic_test(SfxtVoiceLanguage voice_language_test.cxx)
sfxt_add_net_logic_test(SfxtCrashNote crash_note_test.cxx)
