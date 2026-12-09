# Ember's updates in SFxT Ember (docs/design/SFXT_UPDATER.md). The game's half (the launch check, News, the update prompt,
# Update now) is the library's runtime, which the sidecar links already; here are the rest:
#   - what of a package is SFxT Ember's: src/ember/PackageInventory.inc, named to the library before it is added
#     (CMakeLists.txt), and the costumes' pictures by name (sfxt_package_files), which the sidecar, the launcher and both
#     programs below link;
#   - the launcher's Updates window and the start of an update that stopped part way (src/ember/SfxtLauncherUpdates), on
#     the library's ui/RecoverySurface, compiled into the launcher's window library as its RecoveryController is
#     (cmake/sfxt_35_launcher_window.cmake);
#   - Updater.exe: the library's updater (ember_updater) under SFxT Ember's product, with the launcher's icon (Icon.rc)
#     and a version of its own;
#   - sfxt_package_check.exe: the updater's own package rules, for scripts/package.ps1.
# An object library: its object goes into each program that links it, so Updater.exe, whose code is otherwise all
# ember_updater's archive, has an object of its own to bring the C runtime its entry point is in.
add_library(sfxt_package_files OBJECT "${SFXT_EMBER_DIR}/SfxtPackageFiles.cxx")
target_link_libraries(sfxt_package_files PRIVATE sfxt_look_stamp sfxt_ember_headers)
target_compile_options(sfxt_package_files PRIVATE /W4 /WX /permissive- "/d1trimfile:${SFXT_SOURCE_ROOT}")
target_link_libraries(sfxt_ember PRIVATE sfxt_package_files)

# The system libraries the library's update code imports (its install paths, release client and package hashes), which
# ember_neutral leaves to the program that links it, as the library's ember_launcher and ember_updater name them.
set(SFXT_UPDATE_IMPORTS pathcch shlwapi bcrypt)

target_sources(sfxt_launcher_window PRIVATE "${SFXT_EMBER_DIR}/SfxtLauncherUpdates.cxx" "${SFXT_EMBER_ROOT}/src/ui/RecoverySurface.cxx")
target_link_libraries(sfxt_launcher_window PRIVATE ember_d3d9_art sfxt_package_files ${SFXT_UPDATE_IMPORTS})

# A Windows program, as SF4 Ember's: its progress window is all a player sees. Its entry, wmain, is ember_updater's.
add_executable(SfxtUpdater WIN32 "${SFXT_SRC}/Icon.rc")
target_include_directories(SfxtUpdater PRIVATE "${SFXT_ROOT}/assets/brand")
set_property(SOURCE "${SFXT_SRC}/Icon.rc" APPEND PROPERTY OBJECT_DEPENDS "${SFXT_ROOT}/assets/brand/sfxt-ember.ico")
sfxt_version_resource(SfxtUpdater "SFxT Ember Updater" Updater.exe)
set_target_properties(SfxtUpdater PROPERTIES OUTPUT_NAME Updater LINKER_LANGUAGE CXX RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/sfxt")
target_link_options(SfxtUpdater PRIVATE "/ENTRY:wmainCRTStartup" "/PDBALTPATH:%_PDB%")
target_link_libraries(SfxtUpdater PRIVATE ember_updater sfxt_ember_product sfxt_package_files)
add_dependencies(SfxtLauncher SfxtUpdater)

add_executable(sfxt_package_check "${SFXT_SRC}/PackageCheck.cxx")
target_link_libraries(sfxt_package_check PRIVATE ember_neutral sfxt_ember_product sfxt_package_files sfxt_ember_headers
    ${SFXT_UPDATE_IMPORTS})
target_compile_options(sfxt_package_check PRIVATE /W4 /WX /permissive- "/d1trimfile:${SFXT_SOURCE_ROOT}")
