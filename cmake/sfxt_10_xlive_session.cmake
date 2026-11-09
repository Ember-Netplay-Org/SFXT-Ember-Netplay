# XC1: the xlive core's user, notification, overlapped and handle answers (BUILD_PLAN §3 XC1, XLIVE_API §3-§5), and the
# session, search and QoS ordinals, which say no session since the game's online flow is gone (PIVOT_SF4_STYLE.md).
target_sources(sfxt_xlive_core PRIVATE
    "${SFXT_XLIVE_DIR}/core/Identity.cxx"
    "${SFXT_XLIVE_DIR}/core/Overlapped.cxx"
    "${SFXT_XLIVE_DIR}/core/Notify.cxx"
    "${SFXT_XLIVE_DIR}/core/Handles.cxx"
    "${SFXT_XLIVE_DIR}/core/User.cxx"
    "${SFXT_XLIVE_DIR}/core/ApiUser.cxx"
    "${SFXT_XLIVE_DIR}/core/ApiSession.cxx")
# Identity reads the user name (GetUserNameW) and the MachineGuid (RegGetValueA).
target_link_libraries(sfxt_xlive_core PUBLIC advapi32)
