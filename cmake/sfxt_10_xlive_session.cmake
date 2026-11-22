# XC1: the xlive core's user, notification, overlapped, handle, session, search and QoS answers (BUILD_PLAN §3 XC1,
# XLIVE_API §3-§7), added to S0's static library.
target_sources(sfxt_xlive_core PRIVATE
    "${SFXT_XLIVE_DIR}/core/Identity.cxx"
    "${SFXT_XLIVE_DIR}/core/NameBook.cxx"
    "${SFXT_XLIVE_DIR}/core/Overlapped.cxx"
    "${SFXT_XLIVE_DIR}/core/Notify.cxx"
    "${SFXT_XLIVE_DIR}/core/Handles.cxx"
    "${SFXT_XLIVE_DIR}/core/Session.cxx"
    "${SFXT_XLIVE_DIR}/core/Search.cxx"
    "${SFXT_XLIVE_DIR}/core/Qos.cxx"
    "${SFXT_XLIVE_DIR}/core/ApiUser.cxx"
    "${SFXT_XLIVE_DIR}/core/ApiSession.cxx")
# Identity reads the user name (GetUserNameW) and the MachineGuid (RegGetValueA).
target_link_libraries(sfxt_xlive_core PUBLIC advapi32)
# NAME: Identity reads the saved player name from ember-settings.json (header-only).
target_link_libraries(sfxt_xlive_core PRIVATE nlohmann_json::nlohmann_json)
