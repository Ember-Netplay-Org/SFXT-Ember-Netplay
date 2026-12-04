// Where code and files are in the process (ModulePlace.hxx).
#include "ModulePlace.hxx"

#include <cstdio>
#include <cstring>

namespace sfxt::game {

void Where(std::uintptr_t address, char* out, std::size_t size)
{
	HMODULE module = nullptr;
	char path[MAX_PATH] = "?";
	if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
			reinterpret_cast<LPCSTR>(address), &module))
		GetModuleFileNameA(module, path, MAX_PATH);
	const char* name = std::strrchr(path, '\\');
	std::snprintf(out, size, "%s+%lx", name ? name + 1 : path,
		static_cast<unsigned long>(address - reinterpret_cast<std::uintptr_t>(module)));
}

std::wstring FolderOf(HMODULE module)
{
	wchar_t path[MAX_PATH] = {};
	GetModuleFileNameW(module, path, MAX_PATH);
	const std::wstring file(path);
	return file.substr(0, file.find_last_of(L"\\/"));
}

std::wstring GameFolder()
{
	return FolderOf(nullptr);
}

std::wstring SidecarFolder()
{
	HMODULE self = nullptr;
	GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
		reinterpret_cast<LPCWSTR>(&SidecarFolder), &self);
	return FolderOf(self);
}

} // namespace sfxt::game
