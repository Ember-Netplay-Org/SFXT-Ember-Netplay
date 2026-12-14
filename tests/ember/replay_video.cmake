# SFxT Ember's replay video remux (src/ember/ReplayVideo.cxx: Combine): two distinct clips encoded by Ember's own
# encoder concatenated in order, a stale output replaced only on success, and invalid inputs leaving it untouched. No
# game or D3D9 device; Media Foundation encoder needed, so it skips where none is installed.
sfxt_add_unit_test(NAME SfxtReplayVideo LABELS unit SOURCES ReplayVideoTests.cxx
    LIBS sfxt_ember STD 20 TIMEOUT 120 SKIP_RETURN_CODE 77)
target_link_options(SfxtReplayVideoTest PRIVATE "/DELAYLOAD:MMDevAPI.dll" "/DELAYLOAD:d3d11.dll" "/DELAYLOAD:dxgi.dll")
