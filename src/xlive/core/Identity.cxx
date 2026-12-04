#include "Identity.hxx"

#include <windows.h>

namespace xlive {

std::optional<std::string> SidecarName(sidecar::PlayerNameFn sidecar) {
	if (!sidecar) return std::nullopt;
	char name[64] = {};
	const unsigned length = sidecar(name, sizeof name);
	if (!length) return std::nullopt;
	return std::string(name, length);
}

std::optional<std::string> DisplayName(const std::string& name) {
	std::string out;
	for (char c : name)
		if (c >= 0x20 && c <= 0x7E) out.push_back(c);
	const size_t first = out.find_first_not_of(' ');
	if (first == std::string::npos) return std::nullopt;
	out = out.substr(first, out.find_last_not_of(' ') - first + 1);
	if (out.size() > kMaxUserName) out.resize(kMaxUserName);
	return out;
}

Identity MakeIdentity(const std::optional<std::string>& name) {
	Identity id;
	if (name) id.name = DisplayName(*name).value_or(kDefaultUserName);
	return id;
}

Identity IdentityFromSidecar() {
	for (const wchar_t* name : sidecar::kLoadedNames) {
		if (const HMODULE module = GetModuleHandleW(name))
			return MakeIdentity(SidecarName(reinterpret_cast<sidecar::PlayerNameFn>(GetProcAddress(module, sidecar::kPlayerNameExport))));
	}
	return MakeIdentity(std::nullopt);
}

} // namespace xlive
