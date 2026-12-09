# SFxT Ember's updates where they are its own (docs/design/SFXT_UPDATER.md): its repository and channel, its releases as
# the update check reads them, the launcher's update options (src/ember/SfxtLauncherUpdates.hxx), the package files the
# updater allows (src/ember/PackageInventory.inc, SfxtPackageFiles.cxx) and the update words.
sfxt_add_unit_test(NAME SfxtUpdates LABELS unit SOURCES updates_test.cxx STD 20 TIMEOUT 15
    LIBS ember_neutral sfxt_ember_product sfxt_package_files sfxt_ember_headers nlohmann_json::nlohmann_json ${SFXT_UPDATE_IMPORTS})
target_include_directories(SfxtUpdatesTest PRIVATE "${SFXT_ROOT}/src")
