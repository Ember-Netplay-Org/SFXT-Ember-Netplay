# SETTINGS: SF4 Ember's Online Play settings on disk for SFxT Ember (src/sfxt/ui/EmberSettings, <data dir>\ember-settings.json
# through SF4 Ember's own JSON store and preference helpers, sf4e_settings in sf4e_ui), the room's delay row on the
# sidecar's DELAY, the last room on Join, and the first start's "no save yet" (src/sfxt/FirstStart.hxx, RoomLink.cxx).
# The glue (EmberOnline.cxx) uses the settings' rules, so they join its sources: the sidecar, the lab and the
# SfxtEmberOnline test get them through SFXT_EMBER_UI_SOURCES (cmake/sfxt_27_room.cmake).
set(SFXT_SETTINGS_SOURCES "${SFXT_SRC}/ui/EmberSettings.cxx")
list(APPEND SFXT_EMBER_UI_SOURCES ${SFXT_SETTINGS_SOURCES})
target_sources(SfxtSidecar PRIVATE ${SFXT_SETTINGS_SOURCES})
if(TARGET SfxtUiLab)
    target_sources(SfxtUiLab PRIVATE ${SFXT_SETTINGS_SOURCES})
endif()
