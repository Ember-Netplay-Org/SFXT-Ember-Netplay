# The build scripts' own pieces, run by the build PC's PowerShell 7 (natively: a script is not an executable target, so
# a cross build's emulator is not put before it). Without pwsh they are not registered.
#   SfxtScriptsHeaderDeps: scripts/HeaderDeps.ps1, the check that compiles again objects whose recorded headers a
#   compiler cache hit took from another checkout.
find_program(SFXT_PWSH NAMES pwsh)
if(SFXT_PWSH)
	add_test(NAME SfxtScriptsHeaderDeps
		COMMAND ${SFXT_PWSH} -NoProfile -ExecutionPolicy Bypass -File "${CMAKE_CURRENT_LIST_DIR}/header_deps_test.ps1"
			-Work "${CMAKE_CURRENT_BINARY_DIR}/scripts-tests")
	set_tests_properties(SfxtScriptsHeaderDeps PROPERTIES TIMEOUT 120)
	sfxt_test_labels(SfxtScriptsHeaderDeps script)
else()
	message(STATUS "SfxtScriptsHeaderDeps: pwsh not found, test not registered")
endif()
