# Street Fighter X Tekken netplay: launcher, sidecar and the room's UI lab.
# Not a project of its own: SF4 Ember Netplay (ember/, its sfxt-host branch) adds this
# directory when configured with -DSFXT_SOURCE_DIR=<this checkout>, and supplies its UI
# library (sf4e_ui), Detours, Dear ImGui and GGPO. Configure with -DVCPKG_MANIFEST_DIR=<this
# checkout> so vcpkg installs this vcpkg.json (Ember's packages and Sentry's); scripts/build.ps1 does.
set(SFXT_VERSION "1.0.0")
# The beta until 1.0.0 is stable: beta.<n>, one up for each bugfix release (shown as "Beta <n>"); empty for a stable.
set(SFXT_PRERELEASE "beta.10")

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

set(SFXT_SRC "${CMAKE_CURRENT_SOURCE_DIR}/src/sfxt")
add_library(SfxtSidecar SHARED "${SFXT_SRC}/Sidecar.cxx" "${SFXT_SRC}/Log.cxx" "${SFXT_SRC}/System.cxx" "${SFXT_SRC}/Room.cxx"
    "${SFXT_SRC}/Match.cxx" "${SFXT_SRC}/RoomOverlay.cxx" "${SFXT_SRC}/ui/RoomScreen.cxx" "${SFXT_SRC}/Expiry.cxx" "${SFXT_SRC}/Reports.cxx"
    "${SFXT_SRC}/patch/Patch.cxx" "${SFXT_SRC}/patch/Redirect.cxx")
add_executable(SfxtLauncher WIN32 "${SFXT_SRC}/Launcher.cxx" "${SFXT_SRC}/patch/Patch.cxx")   # packed as sfxt-ember-launcher.exe
# The Ember SFxT Patch from a command line (docs/design/patch/EMBER_PATCH.md). asInvoker: an exe named "Patch"
# is otherwise elevated by Windows installer detection.
add_executable(SfxtPatch "${SFXT_SRC}/patch/PatchTool.cxx" "${SFXT_SRC}/patch/Patch.cxx")
target_link_libraries(SfxtPatch PRIVATE nlohmann_json::nlohmann_json bcrypt)
target_link_options(SfxtPatch PRIVATE "/MANIFESTUAC:level='asInvoker' uiAccess='false'")
set_target_properties(SfxtPatch PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
find_path(DETOURS_INCLUDE_DIR "detours/detours.h")
foreach(target SfxtSidecar SfxtLauncher)
    target_link_libraries(${target} PRIVATE ${LIB_DETOURS})
    target_include_directories(${target} PRIVATE "${DETOURS_INCLUDE_DIR}")
    set_target_properties(${target} PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
    # The binaries name their debug file by name, not by the build PC's path; __FILE__ starts at the checkout.
    target_link_options(${target} PRIVATE "/PDBALTPATH:%_PDB%")
    file(TO_NATIVE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/" SFXT_SOURCE_ROOT)
    target_compile_options(${target} PRIVATE "/d1trimfile:${SFXT_SOURCE_ROOT}")
endforeach()
target_link_libraries(SfxtLauncher PRIVATE shell32 advapi32 bcrypt nlohmann_json::nlohmann_json)
# Ember's headers are included as <ui/...>.
target_include_directories(SfxtSidecar PRIVATE "${CMAKE_SOURCE_DIR}/src" "${SFXT_GENERATED}")
find_package(sentry CONFIG REQUIRED)
target_link_libraries(SfxtSidecar PRIVATE imgui::imgui sf4e_ui ggpo::GGPO nlohmann_json::nlohmann_json sentry::sentry
    "d3d9" "ws2_32" "winhttp" "bcrypt")

if(BUILD_TESTING)
    # The Ember SFxT Patch core's unit tests (made-up files only).
    add_executable(SfxtPatchTest "${SFXT_SRC}/patch/test/PatchTest.cxx" "${SFXT_SRC}/patch/Patch.cxx" "${SFXT_SRC}/patch/Redirect.cxx")
    target_link_libraries(SfxtPatchTest PRIVATE nlohmann_json::nlohmann_json bcrypt ${LIB_DETOURS})
    target_include_directories(SfxtPatchTest PRIVATE "${DETOURS_INCLUDE_DIR}")
    target_link_options(SfxtPatchTest PRIVATE "/MANIFESTUAC:level='asInvoker' uiAccess='false'")
    set_target_properties(SfxtPatchTest PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
    add_test(NAME SfxtPatchTest COMMAND SfxtPatchTest)
    # The room's lab (src/sfxt/lab/SfxtUiLab.cxx): RoomScreen on fake rooms.
    add_executable(SfxtUiLab WIN32 "${SFXT_SRC}/lab/SfxtUiLab.cxx" "${SFXT_SRC}/ui/RoomScreen.cxx")
    target_include_directories(SfxtUiLab PRIVATE "${CMAKE_SOURCE_DIR}/src")
    target_compile_definitions(SfxtUiLab PRIVATE SF4E_LAB_ASSET_ROOT="${CMAKE_SOURCE_DIR}/assets/selection")
    target_link_libraries(SfxtUiLab PRIVATE sf4e_ui "d3d9" "xinput" "shell32")
endif()

# Each work package adds its targets and sources in its own cmake/sfxt_<NN>_<name>.cmake, included here in NN order,
# so packages built in parallel never edit this file (docs/design/online/BUILD_PLAN.md §5).
set(SFXT_ROOT "${CMAKE_CURRENT_SOURCE_DIR}")
file(GLOB SFXT_MODULES CONFIGURE_DEPENDS "${SFXT_ROOT}/cmake/sfxt_*.cmake")
list(SORT SFXT_MODULES)
foreach(module IN LISTS SFXT_MODULES)
    include("${module}")
endforeach()

# SFxT's own tests (tests/), without Ember's ~200: scripts/test.ps1 turns them on and runs them with
# ctest --test-dir out\sfxt.
option(SFXT_BUILD_TESTS "SFxT tests" OFF)
if(SFXT_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
