# The xlive core's frozen parts (S0): the I2 link codec and the I1 seats and addresses.
sfxt_add_unit_test(NAME SfxtLinkProtocol LABELS unit SOURCES link_protocol_test.cxx
    LIBS sfxt_xlive_core nlohmann_json::nlohmann_json STD 17 TIMEOUT 15)
sfxt_add_unit_test(NAME SfxtXliveMembers LABELS unit SOURCES members_test.cxx
    LIBS sfxt_xlive_core STD 17 TIMEOUT 15)
