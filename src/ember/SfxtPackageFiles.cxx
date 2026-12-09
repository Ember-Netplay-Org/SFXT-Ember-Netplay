// What of a package is SFxT Ember's beyond its inventory's list (src/ember/PackageInventory.inc): the costumes' pictures the
// package brings in assets\looks, which seed the player's own pictures (SfxtLookCache), named by the one rule for a look's
// name (SfxtLookStamp KeyOfStem). This is the library's game-defined seam for the picture files a package carries by name
// (common/SelectionAssetPath.hxx), which its updater, update check and package checks read through
// common/PackageInventory.hxx IsAllowed, as SF4 Ember's selection art; a file there that no manifest names is the player's.
// The sidecar, the launcher, Updater.exe and sfxt_package_check link it (cmake/sfxt_82_updater.cmake).
#include "common/SelectionAssetPath.hxx"
#include "ember/SfxtLookStamp.hxx"

#include <string>
#include <string_view>

namespace sf4e::selection {

// assets\looks\<stem>.png or <stem>.cut.png, nothing deeper, where the stem is a costume's own colours ("RYU-1"): a custom
// slot's picture is made on the player's PC and is never a package's.
bool IsSelectionAssetPath(const std::wstring& path)
{
	constexpr std::wstring_view kLooks = L"assets\\looks\\";
	const std::wstring_view wide(path);
	if (wide.substr(0, kLooks.size()) != kLooks) return false;
	std::wstring_view name = wide.substr(kLooks.size());
	for (const std::wstring_view picture : {std::wstring_view(L".cut.png"), std::wstring_view(L".png")}) {
		if (name.size() <= picture.size() || name.substr(name.size() - picture.size()) != picture) continue;
		name.remove_suffix(picture.size());
		std::string stem;
		for (const wchar_t c : name) {
			if (c > 0x7F) return false;
			stem += static_cast<char>(c);
		}
		const auto key = sfxte::costumes::KeyOfStem(stem);
		return key && !key->custom;
	}
	return false;
}

} // namespace sf4e::selection
