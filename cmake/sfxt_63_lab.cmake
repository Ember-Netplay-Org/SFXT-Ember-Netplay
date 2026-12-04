# The developer lab (src/lab, docs/design/EMBER_ROLLBACK_CORE.md section 4.1): tools that run inside a lab battle and
# never in a player build (nothing a player runs links sfxt_lab: cmake/sfxt_80_lab_sidecar.cmake). Its files may include
# battle/, game/ and netplay/. CoverageAudit's discovery mode (package B3)
# and the synctest lab (package C3's lab half: SyncTestLab, the battle driver and composition root under SFXT_SYNCTEST;
# LabBot; LabProbe and LabClock, its measurements; StateDump; LabOptions, its switches; FrameRecord, the reference
# run's per-frame record, and SeedAudit, its check of E9's table). sfxt_battle is defined later
# (sfxt_70): a link by name resolves at generation.
if(NOT TARGET sfxt_lab)
    add_library(sfxt_lab STATIC)
    target_include_directories(sfxt_lab PUBLIC "${SFXT_ROOT}/src")
    target_compile_features(sfxt_lab PUBLIC cxx_std_20)
    target_compile_options(sfxt_lab PRIVATE /W4 /WX /permissive- "/d1trimfile:${SFXT_SOURCE_ROOT}")
    target_link_libraries(sfxt_lab PUBLIC sfxt_game)
endif()
set(SFXT_LAB_DIR "${SFXT_ROOT}/src/lab")
target_sources(sfxt_lab PRIVATE
    "${SFXT_LAB_DIR}/ArenaWatch.cxx"
    "${SFXT_LAB_DIR}/Coverage.cxx"
    "${SFXT_LAB_DIR}/CoverageAudit.cxx"
    "${SFXT_LAB_DIR}/EffectTrace.cxx"
    "${SFXT_LAB_DIR}/FrameRecord.cxx"
    "${SFXT_LAB_DIR}/LabBot.cxx"
    "${SFXT_LAB_DIR}/LabOptions.cxx"
    "${SFXT_LAB_DIR}/LabClock.cxx"
    "${SFXT_LAB_DIR}/LabProbe.cxx"
    "${SFXT_LAB_DIR}/TeamWatch.cxx"
    "${SFXT_LAB_DIR}/SeedAudit.cxx"
    "${SFXT_LAB_DIR}/StateDump.cxx"
    "${SFXT_LAB_DIR}/ReplayAudit.cxx"
    "${SFXT_LAB_DIR}/SyncTestLab.cxx"
    "${SFXT_LAB_DIR}/VectorAudit.cxx")
target_link_libraries(sfxt_lab PUBLIC sfxt_battle)
