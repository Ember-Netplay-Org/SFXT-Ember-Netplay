# The Linux/Steam Deck install scripts and the brand assets (package DECK). No C++: one ctest that runs
# tests/linux/Invoke-LinuxTests.ps1 (Python unit tests, the brand check, shellcheck and the installer on a fake
# Steam tree in WSL), labelled script per BUILD_PLAN D16.
find_program(SFXT_PWSH NAMES pwsh)
if(SFXT_PWSH)
	add_test(NAME SfxtLinuxInstall
		COMMAND ${SFXT_PWSH} -NoProfile -ExecutionPolicy Bypass -File ${CMAKE_CURRENT_LIST_DIR}/Invoke-LinuxTests.ps1)
	set_tests_properties(SfxtLinuxInstall PROPERTIES LABELS script TIMEOUT 600)
else()
	message(STATUS "SfxtLinuxInstall: pwsh not found, test not registered")
endif()
