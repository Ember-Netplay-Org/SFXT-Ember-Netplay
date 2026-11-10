# UI1: the native room (BUILD_PLAN §3 UI1). Its model, src/sfxt/NativeRoom.cxx, goes in the sidecar beside the room
# screen and RoomOverlay.cxx, which carries out its effects. The room's lab runs the same model: when Ember's tests
# define the lab here (BUILD_TESTING), the model joins it; otherwise tests/ui/ui.cmake defines the lab for SFxT's tests.
# EmberNet.h (src/xlive/include) is on the sidecar's include path from SC1 (sfxt_20_sidecar_instance.cmake).
target_sources(SfxtSidecar PRIVATE "${SFXT_SRC}/NativeRoom.cxx")
if(TARGET SfxtUiLab)
    target_sources(SfxtUiLab PRIVATE "${SFXT_SRC}/NativeRoom.cxx")
    target_include_directories(SfxtUiLab PRIVATE "${SFXT_ROOT}/src/xlive/include")
endif()
