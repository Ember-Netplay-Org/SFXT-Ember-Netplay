# XC2: XNet addresses and XSockets (BUILD_PLAN §3 XC2) in the xlive core: the virtual socket table over ITransport.
target_sources(sfxt_xlive_core PRIVATE
    "${SFXT_XLIVE_DIR}/core/Net.cxx"
    "${SFXT_XLIVE_DIR}/core/Sockets.cxx"
    "${SFXT_XLIVE_DIR}/core/ApiNet.cxx"
    "${SFXT_XLIVE_DIR}/core/ApiSockets.cxx")
