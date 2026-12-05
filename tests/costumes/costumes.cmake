# Costumes and custom colours (docs/design/EMBER_COSTUMES.md): the player's visit to the Customize mode against a
# made-up game (its way in and out, the player's own Back, F10, its refusals), the pictures' cache stamp, and the save's
# custom colours read from fake memory laid out as the exe's.
sfxt_add_unit_test(NAME SfxtCostumeFlow LABELS unit SOURCES costume_flow_test.cxx LIBS sfxt_costume_flow STD 20 TIMEOUT 15)
sfxt_add_unit_test(NAME SfxtLookStamp LABELS unit SOURCES look_stamp_test.cxx LIBS sfxt_look_stamp sfxt_preview_image STD 20 TIMEOUT 15)
sfxt_add_unit_test(NAME SfxtCustomizeData LABELS unit SOURCES customize_data_test.cxx LIBS sfxt_game STD 20 TIMEOUT 15)
