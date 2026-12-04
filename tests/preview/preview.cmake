# A costume picture's pure half (src/preview/PreviewImage): the viewer box at several resolutions, the crop, the
# shrink, and the PNG written and read back.
sfxt_add_unit_test(NAME SfxtPreviewImage LABELS unit SOURCES preview_image_test.cxx LIBS sfxt_preview_image STD 20 TIMEOUT 15)
# The framing rule (src/preview/LookFit): the backdrop, a figure's box, the fit of a standing, wide, tall and tiny figure.
sfxt_add_unit_test(NAME SfxtLookFit LABELS unit SOURCES look_fit_test.cxx LIBS sfxt_preview_image STD 20 TIMEOUT 15)
# The cut-out (src/preview/CutOut, LookFit's CoverageBox): alpha from the two grounds, the game's finished colour, glow
# kept as light, the straight picture for the picker, the box from coverage.
sfxt_add_unit_test(NAME SfxtCutOut LABELS unit SOURCES cut_out_test.cxx LIBS sfxt_preview_image STD 20 TIMEOUT 15)
