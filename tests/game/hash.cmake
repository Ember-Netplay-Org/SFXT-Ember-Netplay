# The gameplay hash (src/game/battle/HashMasks, GameplayHash, MementoStore's ForEachRecorded; cmake/sfxt_62_game_hash.cmake)
# and the coverage audit's discovery mode (src/lab/CoverageAudit, cmake/sfxt_63_lab.cmake) over synthetic battles whose
# objects record as the engine's record template does (tests/game/FakeMementos.hxx). No game. The mask table's own
# checks run against both exes' address tables.
sfxt_add_unit_test(NAME SfxtGameHashMasks LABELS unit SOURCES hash_masks_test.cxx LIBS sfxt_game STD 20 TIMEOUT 15)
sfxt_add_unit_test(NAME SfxtGameGameplayHash LABELS unit SOURCES gameplay_hash_test.cxx LIBS sfxt_game STD 20 TIMEOUT 120)
sfxt_add_unit_test(NAME SfxtLabCoverageAudit LABELS unit SOURCES coverage_audit_test.cxx LIBS sfxt_lab STD 20 TIMEOUT 15)
