# SKEW: the online battle's start gate (net/StartGate.hxx): every fighter steps its second GGPO frame together. Header
# only, no game or GGPO (logic.cmake defines sfxt_add_net_logic_test and sorts before this file). The GGPO rows are
# SfxtNetSessionStartSkew* (tests/ggpo/net_session.cmake).
sfxt_add_net_logic_test(SfxtStartGate start_gate_test.cxx)
