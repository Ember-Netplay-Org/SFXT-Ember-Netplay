# SC2: GGPO on the online battle (BUILD_PLAN §3 SC2). NetSession.cxx opens the battle's GGPO session from its plan
# (src/sfxt/net/SessionLayout.hxx) and has no game code, so the in-process GGPO tests (tests/ggpo/net_session.cmake)
# link the same file. The I9 director override's hooks live in OnlineBattle.cxx (SC3's target file).
target_sources(SfxtSidecar PRIVATE "${SFXT_SRC}/NetSession.cxx")
