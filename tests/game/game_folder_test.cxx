// game/ModulePlace GameFolder: the game folder in the game's process is the running exe's own folder (here the test's),
// whatever the current folder, the PATH or any Steam install say.
#include "game/ModulePlace.hxx"
#include "test_support.hxx"

#include <windows.h>

#include <cstdio>
#include <string>

namespace {

bool Same(const std::wstring& got, const std::wstring& want) {
	if (got != want) std::fwprintf(stderr, L"GameFolder: %ls, the exe's folder: %ls\n", got.c_str(), want.c_str());
	return got == want;
}

} // namespace

int main() {
	wchar_t exe[MAX_PATH] = {};
	GetModuleFileNameW(nullptr, exe, MAX_PATH);
	const std::wstring path(exe);
	const std::wstring folder = path.substr(0, path.find_last_of(L"\\/"));
	CHECK(Same(sfxt::game::GameFolder(), folder));
	CHECK(Same(sfxt::game::GameFolder(), sfxt::game::FolderOf(nullptr)));
	// The current folder does not move it.
	wchar_t temp[MAX_PATH] = {};
	GetTempPathW(MAX_PATH, temp);
	SetCurrentDirectoryW(temp);
	CHECK(Same(sfxt::game::GameFolder(), folder));
	return 0;
}
