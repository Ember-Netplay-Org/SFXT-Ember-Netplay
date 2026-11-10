# LinkTransport (package XT): xlive's real ITransport, the I2 client of the bridge or hub on 127.0.0.1:L.
# timeGetTime is its clock (winmm).
target_sources(sfxt_xlive_core PRIVATE "${SFXT_XLIVE_DIR}/core/LinkTransport.cxx")
target_link_libraries(sfxt_xlive_core PUBLIC winmm)
