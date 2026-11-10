# AUDIO: the content ordinals (XLIVE_API §10a) as the game's DLC loader calls them, on a folder of made-up packs, and
# the ten licence packs of the install on this PC when it is here.
sfxt_add_unit_test(NAME SfxtXliveContent LABELS unit SOURCES content_test.cxx LIBS sfxt_xlive_core STD 17 TIMEOUT 30)
