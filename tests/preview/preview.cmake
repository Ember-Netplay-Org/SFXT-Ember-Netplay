# The preview capture's pure half (src/preview/PreviewImage): the viewer box at several resolutions, the crop, the
# shrink, the PNG's chunks, and capture.txt's commands.
sfxt_add_unit_test(NAME SfxtPreviewImage LABELS unit SOURCES preview_image_test.cxx LIBS sfxt_preview_image STD 20 TIMEOUT 15)
