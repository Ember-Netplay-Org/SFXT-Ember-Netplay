# AUDIO: the content ordinals (5360, 5350, 5355; XLIVE_API §10a), so the game's DLC loader mounts the licence packs of the
# player's own install (src/xlive/core/Content.hxx).
target_sources(sfxt_xlive_core PRIVATE
    "${SFXT_XLIVE_DIR}/core/Content.cxx"
    "${SFXT_XLIVE_DIR}/core/ApiContent.cxx")
