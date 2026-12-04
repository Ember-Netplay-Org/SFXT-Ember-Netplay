# The local user, notifications, handles and overlapped results (XLIVE_API §3-§5): one test each, on the xlive core.
foreach(name Identity Overlapped Notify)
    string(TOLOWER "${name}" file)
    sfxt_add_unit_test(NAME SfxtXlive${name} LABELS unit SOURCES ${file}_test.cxx
        LIBS sfxt_xlive_core STD 17 TIMEOUT 30)
endforeach()
