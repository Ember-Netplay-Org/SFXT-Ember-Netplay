# The I7 impairment model (package IMP): the header-only C++ model the GGPO mesh proxy uses, checked against
# tests/data/impair-golden.json. The Rust bridge's copy is checked against the same file in impair_rust.cmake (parked with
# the bridge). Label ggpo (D16: impairment).
sfxt_add_unit_test(NAME SfxtImpairGolden LABELS ggpo SOURCES impair_golden_test.cxx
    LIBS nlohmann_json::nlohmann_json STD 17 TIMEOUT 30)
