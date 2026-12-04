# M3 W3 (docs/design/EMBER_MATCH_FLOW.md): the launch's Setting on fake memory (every forced field, two machines' bytes
# equal) and the menus' state machine.
sfxt_add_unit_test(NAME SfxtGameVersusLaunch LABELS unit SOURCES versus_launch_test.cxx LIBS sfxt_game STD 20 TIMEOUT 15)
sfxt_add_unit_test(NAME SfxtGameMenuFlow LABELS unit SOURCES menu_flow_test.cxx LIBS sfxt_game STD 20 TIMEOUT 15)
