# COMPAT: the offline ordinals the compat stub sfxt_xlive_compat.dll answered until Ember's xlive.dll answered all 114
# itself (BUILD_PLAN D23, U14; XLIVE_API §10b): protected buffers, protected data, profile settings, and the LIVE
# services and guide screens that say "not available".
target_sources(sfxt_xlive_core PRIVATE
    "${SFXT_XLIVE_DIR}/core/PBuffer.cxx"
    "${SFXT_XLIVE_DIR}/core/ApiProfile.cxx"
    "${SFXT_XLIVE_DIR}/core/ApiOffline.cxx")
