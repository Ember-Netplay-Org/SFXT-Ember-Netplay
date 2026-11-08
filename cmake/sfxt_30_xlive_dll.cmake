# Ember's xlive.dll (package XD): the game's GFWL ordinals over the xlive core, and the launcher that loads it into the
# game in place of the game folder's own (src/sfxt/XliveRedirect.cxx), with its icon.
set(SFXT_XLIVE_DLL_DIR "${SFXT_ROOT}/src/xlive/dll")

# The .def: src/xlive/dll/xlive.def (the EmberNet exports) plus one row per Ordinals.inc line, F rows forwarded to the
# compat stub by ordinal (BUILD_PLAN D23), I and S rows exported from Exports.cxx's Ember_<Name>.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${SFXT_XLIVE_DLL_DIR}/Ordinals.inc" "${SFXT_XLIVE_DLL_DIR}/xlive.def")
file(READ "${SFXT_XLIVE_DLL_DIR}/xlive.def" SFXT_XLIVE_DEF)
file(STRINGS "${SFXT_XLIVE_DLL_DIR}/Ordinals.inc" SFXT_XLIVE_ROWS REGEX "^XLIVE_ORDINAL")
set(SFXT_XLIVE_ROW_COUNT 0)
foreach(row IN LISTS SFXT_XLIVE_ROWS)
    if(NOT row MATCHES "^XLIVE_ORDINAL\\(([0-9]+), ([A-Za-z0-9_]+), ([0-9]+), ([FIS])\\)$")
        message(FATAL_ERROR "Ordinals.inc: not a row of the form XLIVE_ORDINAL(ord, Name, argBytes, F|I|S): ${row}")
    endif()
    if(CMAKE_MATCH_4 STREQUAL "F")
        string(APPEND SFXT_XLIVE_DEF "    ${CMAKE_MATCH_2} = sfxt_xlive_compat.#${CMAKE_MATCH_1} @${CMAKE_MATCH_1}\n")
    else()
        string(APPEND SFXT_XLIVE_DEF "    ${CMAKE_MATCH_2} = Ember_${CMAKE_MATCH_2} @${CMAKE_MATCH_1}\n")
    endif()
    math(EXPR SFXT_XLIVE_ROW_COUNT "${SFXT_XLIVE_ROW_COUNT} + 1")
endforeach()
if(NOT SFXT_XLIVE_ROW_COUNT EQUAL 114)
    message(FATAL_ERROR "Ordinals.inc: ${SFXT_XLIVE_ROW_COUNT} rows, the game needs 114 (113 imports and ordinal 8)")
endif()
# Rewritten only when it changes, so a configure does not relink xlive.dll.
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/xlive.def.new" "${SFXT_XLIVE_DEF}")
configure_file("${CMAKE_CURRENT_BINARY_DIR}/xlive.def.new" "${CMAKE_CURRENT_BINARY_DIR}/xlive.def" COPYONLY)

# link.exe refuses forwarders in a .def given to /DEF ("unresolved external symbol", 14.44 and 14.51 alike), but lib.exe
# turns the same .def into the export object and import library, forwarders included, and link.exe takes that object.
# Every internal name is __cdecl (Ember_<Name> and EmberNet_*), so lib.exe finds them by their plain names.
set(SFXT_XLIVE_EXPORTS "${CMAKE_CURRENT_BINARY_DIR}/xlive_exports")
add_custom_command(OUTPUT "${SFXT_XLIVE_EXPORTS}.exp" "${SFXT_XLIVE_EXPORTS}.lib"
    COMMAND "${CMAKE_AR}" /nologo /machine:x86 "/def:${CMAKE_CURRENT_BINARY_DIR}/xlive.def" "/out:${SFXT_XLIVE_EXPORTS}.lib"
    DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/xlive.def"
    COMMENT "xlive.dll's export table"
    VERBATIM)
add_custom_target(xlive_exports DEPENDS "${SFXT_XLIVE_EXPORTS}.exp")

add_library(xlive SHARED
    "${SFXT_XLIVE_DLL_DIR}/Exports.cxx"
    "${SFXT_XLIVE_DLL_DIR}/EmberNet.cxx"
    "${SFXT_XLIVE_DLL_DIR}/DllMain.cxx")
add_dependencies(xlive xlive_exports)
target_link_options(xlive PRIVATE "${SFXT_XLIVE_EXPORTS}.exp")
set_property(TARGET xlive APPEND PROPERTY LINK_DEPENDS "${SFXT_XLIVE_EXPORTS}.exp")
target_link_libraries(xlive PRIVATE sfxt_xlive_core ws2_32 winmm)
set_target_properties(xlive PROPERTIES OUTPUT_NAME xlive CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
# As the sidecar and the launcher: the debug file by name, __FILE__ from the checkout.
target_link_options(xlive PRIVATE "/PDBALTPATH:%_PDB%")
target_compile_options(xlive PRIVATE "/d1trimfile:${SFXT_XLIVE_TRIM}")

# The launcher: the import redirect, the icon, the data-dir rule (header-only, src/xlive/core/DataDir.hxx), and xlive.dll
# built whenever it is (it is what the launcher loads).
target_sources(SfxtLauncher PRIVATE "${SFXT_SRC}/XliveRedirect.cxx" "${SFXT_SRC}/Launcher.rc")
target_include_directories(SfxtLauncher PRIVATE "${SFXT_ROOT}/assets/brand" "${SFXT_ROOT}/src/xlive/core")
set_property(SOURCE "${SFXT_SRC}/Launcher.rc" APPEND PROPERTY OBJECT_DEPENDS "${SFXT_ROOT}/assets/brand/sfxt-ember.ico")
add_dependencies(SfxtLauncher xlive)
