#pragma once

#include <filesystem>
#include <system_error>

// The game's first start (BUILD_PLAN FIRST-START, docs/guides/FIRST_START.md): until the game has made its save, every
// mode ends in "Failed to load game", online included, so Ember's room screen tells the player to finish the first
// start before it opens or joins a room (RoomLink.cxx, as a reason rooms are blocked, native::Inputs::blocked). A room
// opened at boot (SFXT_ROOM) is not held: FLOW answers the first start's questions on its way (UNLOCK).
// The save is <Documents>\CAPCOM\SFTK\savedata\<xuid %016I64x>\save.dat (SAVES.md §1), Documents being the game's
// SHGetFolderPath(CSIDL_PERSONAL) (the instance's own with SFXT_DOCUMENTS=instance, Documents.hxx). The rules are inline
// (the unit test includes this header alone).
namespace sfxt::firststart {

// The offline user's save folder (SFXT_SAVE_XUID unset: 0x7F92F9 patched, Instance.hxx SaveXuid::Offline).
constexpr const wchar_t* kOfflineFolder = L"1000100010001000";

// What the room screen says while there is no save.
constexpr const char* kNoSave =
    "The game has no save yet. Finish its first start before going online: at the title choose Yes to create the save "
    "data, then answer the main menu's notices.";

inline std::filesystem::path SaveRoot(const std::filesystem::path& documents) { return documents / L"CAPCOM" / L"SFTK" / L"savedata"; }

// Whether the game has a save under `documents`: the offline user's when `offlineUser` (the default), else any user's
// (SFXT_SAVE_XUID=online keeps a save per XUID, whichever xlive reports).
inline bool HasSave(const std::filesystem::path& documents, bool offlineUser) {
	std::error_code ec;
	const std::filesystem::path root = SaveRoot(documents);
	if (offlineUser) return std::filesystem::is_regular_file(root / kOfflineFolder / L"save.dat", ec);
	for (std::filesystem::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec))
		if (it->is_directory(ec) && std::filesystem::is_regular_file(it->path() / L"save.dat", ec)) return true;
	return false;
}

} // namespace sfxt::firststart
