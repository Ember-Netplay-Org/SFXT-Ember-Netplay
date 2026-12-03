# SFxT Ember Netplay: Street Fighter X Tekken (32-bit). A project of its own on the Ember library
# (the maintainer's checkout, SFXT_EMBER_ROOT; its cmake/ember-library is added below), as SFV Ember is. scripts/build.ps1
# configures it: it names the library, the vcpkg triplet and overlays, and the compiler.
cmake_minimum_required(VERSION 3.25)
project(sfxt_ember LANGUAGES CXX RC)

set(SFXT_VERSION "1.0.0")
# The beta until 1.0.0 is stable: beta.<n>, one up for each bugfix release (shown as "Beta <n>"); empty for a stable.
set(SFXT_PRERELEASE "beta.15")

# The version, for the log, the crash reports' release and the package names. A nightly build appends a suffix
# (scripts/build.ps1 -VersionSuffix -nightly.<date>.<commit>); version.txt holds the whole of it for the scripts.
set(SFXT_VERSION_SUFFIX "" CACHE STRING "appended to the version: -nightly.<date>.<commit> for a nightly build")
if(SFXT_PRERELEASE)
    set(SFXT_EMBER_VERSION "${SFXT_VERSION}-${SFXT_PRERELEASE}${SFXT_VERSION_SUFFIX}")
else()
    set(SFXT_EMBER_VERSION "${SFXT_VERSION}${SFXT_VERSION_SUFFIX}")
endif()
# A nightly is a test build: it stops playing online 7 days after it was built, by our server's clock (Expiry.cxx).
string(TIMESTAMP SFXT_EMBER_BUILT_AT "%s" UTC)
if(SFXT_BUILT_AT)   # tests only: a build time to test the expiry with (-DSFXT_BUILT_AT=<seconds since 1970>)
    set(SFXT_EMBER_BUILT_AT ${SFXT_BUILT_AT})
endif()
if(SFXT_VERSION_SUFFIX MATCHES "nightly")
    set(SFXT_EMBER_EXPIRES 1)
else()
    set(SFXT_EMBER_EXPIRES 0)
endif()
set(SFXT_GENERATED "${CMAKE_CURRENT_BINARY_DIR}/generated")
file(WRITE "${SFXT_GENERATED}/Version.hxx.in"
     "#pragma once\n#define SFXT_EMBER_VERSION \"@SFXT_EMBER_VERSION@\"\n#define SFXT_EMBER_BUILT_AT @SFXT_EMBER_BUILT_AT@ull\n#define SFXT_EMBER_EXPIRES @SFXT_EMBER_EXPIRES@\n")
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
# Detours starts the game with the launcher's patches (src/sfxt/Launcher.cxx, patch/Redirect.cxx).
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
# SFxT's own bridge, for linked accounts, public rooms and rankings. Not deployed yet: the maintainer's domain is named
# here so the library compiles; until the service exists those pages find no server.
set(EMBER_SERVICE "https://sfxt-bridge.embernetplay.link" CACHE STRING "Origin of SFxT Ember's bridge")
# EXCLUDE_FROM_ALL: what SFxT links is built with it; the library's runtime, launcher and updater are not SFxT's yet.
add_subdirectory("${SFXT_EMBER_ROOT}/cmake/ember-library" "${CMAKE_BINARY_DIR}/ember" EXCLUDE_FROM_ALL)
# The library's headers as <common/...>, <netplay/...>, <ui/...> and by file name from common/, for what includes them
# without linking the library, and for the sources that pick a library header by its file name.
add_library(sfxt_ember_headers INTERFACE)
target_include_directories(sfxt_ember_headers INTERFACE "${SFXT_EMBER_ROOT}/src" "${SFXT_EMBER_ROOT}/src/common")
target_compile_features(sfxt_ember_headers INTERFACE cxx_std_20)

# SFxT's adapter for the library (src/ember): the roster and the pick codec over the library's shared pick. It links
# the library's neutral set, so everything the library adds for a game arrives through it.
add_library(sfxt_ember_adapter STATIC src/ember/SfxtRoster.cxx src/ember/SfxtPick.cxx)
target_include_directories(sfxt_ember_adapter PUBLIC src)
target_link_libraries(sfxt_ember_adapter PUBLIC sfxt_ember_headers ember_neutral)

# The launcher and the command-line patch tool: no Ember library, no fork.
set(SFXT_ROOT "${CMAKE_CURRENT_SOURCE_DIR}")
set(SFXT_SRC "${SFXT_ROOT}/src/sfxt")
file(TO_NATIVE_PATH "${SFXT_ROOT}/" SFXT_SOURCE_ROOT)
add_executable(SfxtLauncher WIN32 "${SFXT_SRC}/Launcher.cxx" "${SFXT_SRC}/patch/Patch.cxx")   # packed as sfxt-ember-launcher.exe
target_link_libraries(SfxtLauncher PRIVATE ${LIB_DETOURS} shell32 advapi32 bcrypt nlohmann_json::nlohmann_json)
target_include_directories(SfxtLauncher PRIVATE "${DETOURS_INCLUDE_DIR}")
# The binaries name their debug file by name, not by the build PC's path; __FILE__ starts at the checkout.
target_link_options(SfxtLauncher PRIVATE "/PDBALTPATH:%_PDB%")
target_compile_options(SfxtLauncher PRIVATE "/d1trimfile:${SFXT_SOURCE_ROOT}")
# The Ember SFxT Patch from a command line (docs/design/patch/EMBER_PATCH.md). asInvoker: an exe named "Patch"
# is otherwise elevated by Windows installer detection.
add_executable(SfxtPatch "${SFXT_SRC}/patch/PatchTool.cxx" "${SFXT_SRC}/patch/Patch.cxx")
target_link_libraries(SfxtPatch PRIVATE nlohmann_json::nlohmann_json bcrypt)
target_link_options(SfxtPatch PRIVATE "/MANIFESTUAC:level='asInvoker' uiAccess='false'")

# Parked until the sidecar is re-based on the library (notes/sfxt/PORT_DESIGN.md, milestones M1 to M3): everything that
# needs SF4 Ember's private fork (its UI library sf4e_ui, its overlay and Sentry) to compile. It is the sidecar
# (SfxtSidecar, src/sfxt/Sidecar.cxx), the room's UI lab and the packages that feed them. They stay in the tree
# untouched; this is the one place that keeps them out of the build. When the sidecar is re-based, include
# cmake/sidecar.cmake (the target's definition) before the modules, empty these two lists and delete what is left.
#   SFXT_PARKED_MODULES     cmake/sfxt_*.cmake that add to the sidecar or the lab (the three *_sidecar.cmake files are
#                           the sidecar's halves of modules whose other half builds now)
#   SFXT_PARKED_TEST_AREAS  tests/<area>/*.cmake whose tests need the sidecar, the lab, the fork's UI library, the
#                           retired bridge or a game install
set(SFXT_PARKED_MODULES
    sfxt_20_sidecar_instance sfxt_21_sidecar_online sfxt_22_fast_boot_sidecar sfxt_22_native_room sfxt_23_sidecar_ggpo
    sfxt_24_lobby_flow sfxt_25_notices sfxt_26_hitch sfxt_27_room sfxt_28_lobby_hooks sfxt_29_lobby_pairing
    sfxt_29_settings sfxt_31_dropin_sidecar sfxt_32_shell sfxt_33_sidecar_sound sfxt_40_reports_sidecar)
set(SFXT_PARKED_TEST_AREAS
    bridge/bridge e2e/verdict ggpo/impair_rust linux/linux reports/reports ui/shell ui/settings ui/ui)

# Each work package adds its targets and sources in its own cmake/sfxt_<NN>_<name>.cmake, included here in NN order,
# so packages built in parallel never edit this file (docs/design/online/BUILD_PLAN.md §5).
file(GLOB SFXT_MODULES CONFIGURE_DEPENDS "${SFXT_ROOT}/cmake/sfxt_*.cmake")
list(SORT SFXT_MODULES)
foreach(module IN LISTS SFXT_MODULES)
    get_filename_component(name "${module}" NAME_WE)
    if(NOT name IN_LIST SFXT_PARKED_MODULES)
        include("${module}")
    endif()
endforeach()

# The programs the package ships side by side, as the launcher finds them (xlive.dll beside it).
set_target_properties(SfxtLauncher SfxtPatch xlive PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/sfxt")

# SFxT's own tests (tests/), registered by area. scripts/build.ps1 runs them with ctest.
enable_testing()
add_subdirectory(tests)
