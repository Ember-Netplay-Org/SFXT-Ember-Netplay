# Costumes and custom colours (docs/design/EMBER_COSTUMES.md): the Customize mode driven against a made-up game (the
# driver, the player's visit and its refusals, the pass's pictures, stepping aside and going on, the cache's stamp), and
# the save's custom colours read from fake memory laid out as the exe's.
sfxt_add_unit_test(NAME SfxtCostumeFlow LABELS unit SOURCES costume_flow_test.cxx LIBS sfxt_costume_flow STD 20 TIMEOUT 15)
sfxt_add_unit_test(NAME SfxtCustomizeData LABELS unit SOURCES customize_data_test.cxx LIBS sfxt_game STD 20 TIMEOUT 15)
