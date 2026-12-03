# The developer's preview capture (src/preview, docs/design/EMBER_COSTUME_PREVIEWS.md, the proof of concept): a frame's
# viewer box cropped, shrunk and written as PNG on a harness's command, behind SFXT_PREVIEW_CAPTURE. Not wired into the
# picker. The pure half is a library of its own so its test needs neither Windows' Direct3D nor the sidecar.
add_library(sfxt_preview_image STATIC "${SFXT_ROOT}/src/preview/PreviewImage.cxx")
target_include_directories(sfxt_preview_image PUBLIC "${SFXT_ROOT}/src")
target_compile_features(sfxt_preview_image PUBLIC cxx_std_20)
target_compile_options(sfxt_preview_image PRIVATE /W4 /WX /permissive- "/d1trimfile:${SFXT_SOURCE_ROOT}")
target_link_libraries(sfxt_preview_image PUBLIC ZLIB::ZLIB)

target_sources(SfxtSidecar PRIVATE "${SFXT_ROOT}/src/preview/PreviewCapture.cxx")
target_link_libraries(SfxtSidecar PRIVATE sfxt_preview_image d3d9)
