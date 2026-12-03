# UNLOCK: the instance Documents rules (Documents.hxx), no game.
sfxt_add_unit_test(NAME SfxtDocuments LABELS unit SOURCES documents_test.cxx STD 17 TIMEOUT 15)
target_include_directories(SfxtDocumentsTest PRIVATE "${SFXT_ROOT}/src/sfxt")
