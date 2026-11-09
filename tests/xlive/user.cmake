# XC1: user, notifications, overlapped and handles (BUILD_PLAN §3 XC1). No test sleeps above 50 ms: the fake hub's clock
# is manual.
foreach(name Identity Overlapped Notify)
    string(TOLOWER "${name}" file)
    sfxt_add_unit_test(NAME SfxtXlive${name} LABELS unit SOURCES ${file}_test.cxx
        LIBS sfxt_xlive_core STD 17 TIMEOUT 30)
endforeach()
