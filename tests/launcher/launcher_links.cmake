# The links the launcher takes from the browser (src/sfxt/LauncherLinks.hxx): the ember-sfxt:// scheme's kinds, through the
# library's parsers (the product identity gives the scheme).
sfxt_add_unit_test(NAME SfxtLauncherLinks LABELS unit SOURCES launcher_links_test.cxx STD 17 TIMEOUT 15
    LIBS sfxt_ember_adapter sfxt_ember_product)
target_include_directories(SfxtLauncherLinksTest PRIVATE "${SFXT_ROOT}/src/sfxt")
