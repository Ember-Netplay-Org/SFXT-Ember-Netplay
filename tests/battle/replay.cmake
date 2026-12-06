# Replays (docs/design/EMBER_REPLAYS.md): the file's records round trip, a file cut at any byte (a crash while it was
# written) reads as its whole records, ended early; the recorder's bytes at any moment are such a file, fed from an
# InputHistory as a session fills it. Pure code: no game, no GGPO.
sfxt_add_unit_test(NAME SfxtReplayFile LABELS unit SOURCES replay_file_test.cxx replay_recorder_test.cxx
    LIBS sfxt_battle doctest::doctest STD 20 TIMEOUT 60)
