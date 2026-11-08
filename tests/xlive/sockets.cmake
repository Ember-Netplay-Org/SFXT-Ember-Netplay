# XC2: XNet addresses and XSockets on the fake hub (BUILD_PLAN §3 XC2).
sfxt_add_unit_test(NAME SfxtXliveAddress LABELS unit SOURCES address_test.cxx
    LIBS sfxt_xlive_core STD 17 TIMEOUT 15)
sfxt_add_unit_test(NAME SfxtXliveSockets LABELS unit SOURCES sockets_test.cxx
    LIBS sfxt_xlive_core STD 17 TIMEOUT 30)
