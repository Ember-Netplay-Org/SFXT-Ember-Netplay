# AUDIO: the sidecar's battle sounds (src/sfxt/net/SoundStubs.hxx), header-only like the PL logic in logic.cmake (which
# defines sfxt_add_net_logic_test and sorts before this file).
sfxt_add_net_logic_test(SfxtSoundStubs sound_stubs_test.cxx)
sfxt_add_net_logic_test(SfxtVoiceLanguage voice_language_test.cxx)
