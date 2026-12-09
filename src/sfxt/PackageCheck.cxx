// sfxt_package_check.exe: the updater's own package rules for scripts, under SFxT Ember's inventory (src/ember/
// PackageInventory.inc) and its costumes' pictures (src/ember/SfxtPackageFiles.cxx), as Updater.exe and the update check run
// them. scripts/package.ps1 validates the staged folder with it and hands it to the library's
// scripts/test-updater-download-validation.ps1 for the zip (docs/design/SFXT_UPDATER.md).
//
//   sfxt_package_check --validate <package folder>
//   sfxt_package_check --extract <zip> <folder>

#include "launcher/update/PackageInstaller.hxx"
#include "launcher/update/ZipExtract.hxx"

#include <atomic>
#include <iostream>
#include <string>

int wmain(int argc, wchar_t** argv)
{
	std::string error;
	if (argc == 3 && std::wstring(argv[1]) == L"--validate") {
		if (sf4e::launcher::ValidatePackageFolder(argv[2], error)) return 0;
		std::cerr << error << '\n';
		return 2;
	}
	if (argc == 4 && std::wstring(argv[1]) == L"--extract") {
		const std::atomic<bool> keep{false};
		if (sf4e::launcher::ExtractZip(argv[2], argv[3], error, keep)) return 0;
		std::cerr << error << '\n';
		return 2;
	}
	std::cerr << "usage: sfxt_package_check --validate <folder> | --extract <zip> <folder>\n";
	return 1;
}
