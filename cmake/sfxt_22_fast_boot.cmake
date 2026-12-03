# FB: fast boot (BUILD_PLAN package FB, docs/design/online/FAST_BOOT.md). FastBoot.cxx is the plain part: the sidecar's
# flow, press and countdown rules, and the launcher's sfxt.env setting (--fast-boot on|off). The sidecar's half is
# sfxt_22_fast_boot_sidecar.cmake (parked, see CMakeLists.txt).
target_sources(SfxtLauncher PRIVATE "${SFXT_SRC}/FastBoot.cxx")
