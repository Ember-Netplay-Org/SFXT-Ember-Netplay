# SFxT Ember Netplay: Street Fighter X Tekken (32-bit). A project of its own on the Ember library
# (the maintainer's checkout, SFXT_EMBER_ROOT; its cmake/ember-library is added below), as SFV Ember is. scripts/build.ps1
# configures it: it names the library, the vcpkg triplet and overlays, and the compiler.
cmake_minimum_required(VERSION 3.25)
project(sfxt_ember LANGUAGES CXX RC)

set(SFXT_VERSION "1.0.0")
# SFxT Ember on the Ember library carries on FRaccie's numbering: 1.0.0-beta.<n> (tag v1.0.0-beta.<n>, shown as
# "Beta <n>"), one up for each beta package after his Beta 15; empty for a release. Published as a pre-release.
set(SFXT_PRERELEASE "beta.19")

# The version, for the log, the version resources and the package names. A nightly build appends a suffix
# (scripts/build.ps1 -VersionSuffix -nightly.<date>.<commit>); version.txt holds the whole of it for the scripts.
set(SFXT_VERSION_SUFFIX "" CACHE STRING "appended to the version: -nightly.<date>.<commit> for a nightly build")
if(SFXT_PRERELEASE)
    set(SFXT_EMBER_VERSION "${SFXT_VERSION}-${SFXT_PRERELEASE}${SFXT_VERSION_SUFFIX}")
else()
    set(SFXT_EMBER_VERSION "${SFXT_VERSION}${SFXT_VERSION_SUFFIX}")
endif()
set(SFXT_GENERATED "${CMAKE_CURRENT_BINARY_DIR}/generated")
file(WRITE "${SFXT_GENERATED}/Version.hxx.in" "#pragma once\n#define SFXT_EMBER_VERSION \"@SFXT_EMBER_VERSION@\"\n")
configure_file("${SFXT_GENERATED}/Version.hxx.in" "${SFXT_GENERATED}/Version.hxx" @ONLY)
file(WRITE "${SFXT_GENERATED}/version.txt" "${SFXT_EMBER_VERSION}")

# Street Fighter X Tekken is a 32-bit game: everything here builds for x86 only (the x86-windows-wchar-filenames triplet).
if(NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
    message(FATAL_ERROR "SFxT Ember builds for x86 only (use the x86-windows-wchar-filenames triplet)")
endif()
# His code is C++17; the library's headers and targets are C++20 (the library sets that for its own targets, and
# sfxt_ember_headers asks it of whatever includes them).
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
add_compile_options(/utf-8 /Zc:__cplusplus)
add_compile_definitions(WIN32_LEAN_AND_MEAN NOMINMAX)

# The packages the library links (fmt, ggpo, imgui, nlohmann_json, spdlog, ZLIB, SDL3, CLI11) are found here too: their
# imported targets are not global, so they are not visible to a target of ours that links the library otherwise.
find_package(CLI11 CONFIG REQUIRED)
find_package(doctest CONFIG REQUIRED)
find_package(fmt CONFIG REQUIRED)
find_package(ggpo CONFIG REQUIRED)
find_package(imgui CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)
find_package(SDL3 CONFIG REQUIRED)
find_package(spdlog CONFIG REQUIRED)
find_package(ZLIB REQUIRED)
# Detours starts the game with the sidecar injected and hooks the game from it (src/sfxt/Launcher.cxx, Sidecar.cxx).
find_path(DETOURS_INCLUDE_DIR detours/detours.h REQUIRED)
find_library(LIB_DETOURS detours REQUIRED)

# The Ember library (its checkout is named by scripts/build.ps1 -EmberRoot): the game-neutral code, the runtime and the
# launcher's pieces, compiled as a game outside the library compiles its own. The library takes the product's version and
# the origin of its bridge before it is added.
set(SFXT_EMBER_ROOT "" CACHE PATH "The Ember library checkout")
if(NOT EXISTS "${SFXT_EMBER_ROOT}/cmake/ember-library/CMakeLists.txt")
    message(FATAL_ERROR "SFXT_EMBER_ROOT must name the Ember library checkout (scripts/build.ps1 -EmberRoot); got '${SFXT_EMBER_ROOT}'")
endif()
set(EMBER_APP_VERSION "${SFXT_EMBER_VERSION}")
# SFxT's own bridge, for linked accounts, public rooms and rankings (docs/design/PUBLIC_ROOMS.md: the VPS kit that runs
# it). A lab build may name a local one, -DEMBER_SERVICE=http://127.0.0.1:<port> (that document's "Testing").
set(EMBER_SERVICE "https://sfxt-bridge.embernetplay.link" CACHE STRING "Origin of SFxT Ember's bridge")
# SFxT Ember's package, by which the library's updater, update check and package rules judge a package
# (cmake/sfxt_82_updater.cmake, docs/design/SFXT_UPDATER.md).
set(EMBER_PACKAGE_INVENTORY "${CMAKE_CURRENT_SOURCE_DIR}/src/ember/PackageInventory.inc" CACHE FILEPATH "" FORCE)
# EXCLUDE_FROM_ALL: what SFxT links is built with it; the library's own launcher program is SF4's (SFxT's is src/sfxt).
add_subdirectory("${SFXT_EMBER_ROOT}/cmake/ember-library" "${CMAKE_BINARY_DIR}/ember" EXCLUDE_FROM_ALL)
# The library's headers as <common/...>, <netplay/...>, <ui/...> and by file name from common/, for what includes them
# without linking the library, and for the sources that pick a library header by its file name.
add_library(sfxt_ember_headers INTERFACE)
target_include_directories(sfxt_ember_headers INTERFACE "${SFXT_EMBER_ROOT}/src" "${SFXT_EMBER_ROOT}/src/common")
target_compile_features(sfxt_ember_headers INTERFACE cxx_std_20)

# SFxT's adapter for the library (src/ember): the roster, the gems and the pick codec over the library's shared pick. It links
# the library's neutral set, so everything the library adds for a game arrives through it.
add_library(sfxt_ember_adapter STATIC src/ember/SfxtRoster.cxx src/ember/SfxtLook.cxx src/ember/SfxtGems.cxx src/ember/SfxtPick.cxx)
target_include_directories(sfxt_ember_adapter PUBLIC src)
target_link_libraries(sfxt_ember_adapter PUBLIC sfxt_ember_headers ember_neutral)

# The launcher and the command-line patch tool: no Ember library, no fork.
set(SFXT_ROOT "${CMAKE_CURRENT_SOURCE_DIR}")
set(SFXT_SRC "${SFXT_ROOT}/src/sfxt")
file(TO_NATIVE_PATH "${SFXT_ROOT}/" SFXT_SOURCE_ROOT)
add_executable(SfxtLauncher WIN32 "${SFXT_SRC}/Launcher.cxx" "${SFXT_SRC}/patch/Patch.cxx")   # packed as sfxt-ember-launcher.exe
target_link_libraries(SfxtLauncher PRIVATE ${LIB_DETOURS} shell32 advapi32 bcrypt ole32 uuid nlohmann_json::nlohmann_json)
target_include_directories(SfxtLauncher PRIVATE "${DETOURS_INCLUDE_DIR}")
# The binaries name their debug file by name, not by the build PC's path; __FILE__ starts at the checkout.
target_link_options(SfxtLauncher PRIVATE "/PDBALTPATH:%_PDB%")
target_compile_options(SfxtLauncher PRIVATE "/d1trimfile:${SFXT_SOURCE_ROOT}")
# The Ember SFxT Patch from a command line (docs/design/patch/EMBER_PATCH.md). asInvoker: an exe named "Patch"
# is otherwise elevated by Windows installer detection.
add_executable(SfxtPatch "${SFXT_SRC}/patch/PatchTool.cxx" "${SFXT_SRC}/patch/Patch.cxx")
target_link_libraries(SfxtPatch PRIVATE nlohmann_json::nlohmann_json bcrypt)
target_link_options(SfxtPatch PRIVATE "/MANIFESTUAC:level='asInvoker' uiAccess='false'")

# The sidecar (SfxtSidecar.dll, src/sfxt/Sidecar.cxx), which the launcher injects into SFTK.exe: the port base, Ember's
# shell over the game (sfxt_ember, cmake/sfxt_70_ember_shell.cmake) and the rollback core's room matches, the forced
# Versus match and fast boot. sfxt_ember comes first: its library's Win32 backend for Dear ImGui must be the one linked
# (Dear ImGui itself comes with it). The modules below add the sidecar's other sources.
add_library(SfxtSidecar SHARED "${SFXT_SRC}/Sidecar.cxx" "${SFXT_SRC}/Log.cxx" "${SFXT_SRC}/Match.cxx"
    "${SFXT_SRC}/GameData.cxx" "${SFXT_SRC}/CrashRecord.cxx" "${SFXT_SRC}/HangWatch.cxx" "${SFXT_SRC}/StackScan.cxx" "${SFXT_SRC}/patch/Patch.cxx"
    "${SFXT_SRC}/patch/Redirect.cxx")
target_include_directories(SfxtSidecar PRIVATE "${DETOURS_INCLUDE_DIR}" "${SFXT_GENERATED}")
target_link_libraries(SfxtSidecar PRIVATE sfxt_ember sfxt_ember_headers ${LIB_DETOURS} ggpo::GGPO nlohmann_json::nlohmann_json
    ws2_32 bcrypt dbghelp)
target_link_options(SfxtSidecar PRIVATE "/PDBALTPATH:%_PDB%")
target_compile_options(SfxtSidecar PRIVATE "/d1trimfile:${SFXT_SOURCE_ROOT}")

# The Linux/Steam Deck install scripts' test (tests/linux) runs its installer in WSL: not on the Linux build PC.
set(SFXT_PARKED_TEST_AREAS linux/linux)

# Each work package adds its targets and sources in its own cmake/sfxt_<NN>_<name>.cmake, included here in NN order,
# so packages built in parallel never edit this file (docs/design/online/BUILD_PLAN.md §5).
file(GLOB SFXT_MODULES CONFIGURE_DEPENDS "${SFXT_ROOT}/cmake/sfxt_*.cmake")
list(SORT SFXT_MODULES)
foreach(module IN LISTS SFXT_MODULES)
    include("${module}")
endforeach()

# The programs the package ships side by side, as the launcher finds them (SfxtSidecar.dll and xlive.dll beside it).
set_target_properties(SfxtLauncher SfxtPatch xlive SfxtSidecar PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/sfxt")

# SFxT's own tests (tests/), registered by area. scripts/build.ps1 runs them with ctest.
enable_testing()
add_subdirectory(tests)
