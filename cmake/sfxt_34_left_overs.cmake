# B163: the launcher moves Ember's files left in the game folder away (src/sfxt/LeftOvers.hxx, Launcher.cxx). It reads a
# drop-in's ember.ini with the drop-in's own rules (DropInCore.cxx) and the files' version resources (version.lib).
target_sources(SfxtLauncher PRIVATE "${SFXT_XLIVE_DLL_DIR}/DropInCore.cxx")
target_include_directories(SfxtLauncher PRIVATE "${SFXT_XLIVE_DLL_DIR}")
target_link_libraries(SfxtLauncher PRIVATE version)
