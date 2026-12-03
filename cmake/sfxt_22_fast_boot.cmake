# FB: fast boot (BUILD_PLAN package FB, docs/design/online/FAST_BOOT.md). FastBoot.cxx is the plain part: the sidecar's
# flow, press and countdown rules, and the launcher's sfxt.env setting (--fast-boot on|off).
target_sources(SfxtLauncher PRIVATE "${SFXT_SRC}/FastBoot.cxx")
target_sources(SfxtSidecar PRIVATE "${SFXT_SRC}/FastBoot.cxx")
