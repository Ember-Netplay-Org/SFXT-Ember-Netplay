# The picker's art pipeline (src/ember/SfxtArtFiles, SfxtArchive, SfxtPortraits, SfxtSelectLayout;
# docs/design/EMBER_PICKER.md, "Art"): which of the game's own files and entries show each fighter and stage, and the
# game's select grids, read from the player's game folder at run time and never shipped. Pure code: the standard
# library, zlib and two header-only readers of the Ember library (common/BoundedRead.hxx, common/Inflate.hxx) through
# sfxt_ember_headers, which links nothing. No library ui header, no ember_neutral and no roster (the caller passes the
# codes), so its tests build in seconds. The shell's library (sfxt_ember) links it for the picker's pictures; SfxtDds
# decodes the game's DDS pictures for them.
add_library(sfxt_picker_art STATIC
    "${SFXT_ROOT}/src/ember/SfxtArchive.cxx"
    "${SFXT_ROOT}/src/ember/SfxtArtFiles.cxx"
    "${SFXT_ROOT}/src/ember/SfxtDds.cxx"
    "${SFXT_ROOT}/src/ember/SfxtPortraits.cxx"
    "${SFXT_ROOT}/src/ember/SfxtSelectLayout.cxx")
target_include_directories(sfxt_picker_art PUBLIC "${SFXT_ROOT}/src")
target_compile_features(sfxt_picker_art PUBLIC cxx_std_20)
target_link_libraries(sfxt_picker_art PUBLIC sfxt_ember_headers ZLIB::ZLIB)
# The library's own bar: a warning fails the build.
target_compile_options(sfxt_picker_art PRIVATE /W4 /WX /permissive- "/d1trimfile:${SFXT_SOURCE_ROOT}")

# SfxtArtProbe, the developer program that runs the pipeline against a game folder and writes what it found for
# tools/art/dump_art.py's contact sheets. Not shipped; built on its own (-Target SfxtArtProbe). It names fighters by
# the roster, whose one source file it compiles in (the roster has no dependencies; the adapter keeps its own copy).
add_executable(SfxtArtProbe "${SFXT_ROOT}/tools/art/art_probe.cxx" "${SFXT_ROOT}/src/ember/SfxtRoster.cxx")
target_link_libraries(SfxtArtProbe PRIVATE sfxt_picker_art)
target_compile_options(SfxtArtProbe PRIVATE /W4 /WX /permissive- "/d1trimfile:${SFXT_SOURCE_ROOT}")
