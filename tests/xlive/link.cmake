# LinkTransport (package XT) on real loopback sockets: against the in-test mock bridge, and through the real
# `sfxt-bridge hub` when SFXT_BRIDGE_EXE names it (skipped otherwise).
sfxt_add_unit_test(NAME SfxtXliveLink LABELS unit SOURCES link_transport_test.cxx
    LIBS sfxt_xlive_core STD 17 TIMEOUT 120)

add_test(NAME SfxtXliveLinkHub COMMAND SfxtXliveLinkTest --hub)
set_tests_properties(SfxtXliveLinkHub PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60)
sfxt_test_labels(SfxtXliveLinkHub network)
