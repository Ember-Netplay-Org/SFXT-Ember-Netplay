# The developer lab (src/lab, docs/design/EMBER_ROLLBACK_CORE.md section 4.1): tools that run inside a lab battle and
# never in a player build, so nothing a player runs links sfxt_lab. Its files may include battle/, game/ and netplay/.
# Each lab package adds its files here with target_sources(sfxt_lab PRIVATE ...) from its own cmake file; this one makes
# the target if no earlier file did, and adds CoverageAudit's discovery mode (package B3).
if(NOT TARGET sfxt_lab)
    add_library(sfxt_lab STATIC)
    target_include_directories(sfxt_lab PUBLIC "${SFXT_ROOT}/src")
    target_compile_features(sfxt_lab PUBLIC cxx_std_20)
    target_compile_options(sfxt_lab PRIVATE /W4 /WX /permissive- "/d1trimfile:${SFXT_SOURCE_ROOT}")
    target_link_libraries(sfxt_lab PUBLIC sfxt_game)
endif()
target_sources(sfxt_lab PRIVATE "${SFXT_ROOT}/src/lab/CoverageAudit.cxx")
