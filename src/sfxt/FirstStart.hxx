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

// A save folder's name: the XUID as 16 lower-case hex digits (%016I64x).
inline bool IsSaveFolderName(const std::wstring& name) {
	if (name.size() != 16) return false;
	for (wchar_t c : name)
		if (!((c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'f'))) return false;
	return true;
}

// The save a player made before the game had Ember's xlive (COMPAT, SAVES.md §1b). XLiveLessNess names the folder by its
// own XUID: e0000000xxxxxxxx (its offline XUID, which the sidecar's save patch asks for, so Beta 1's) or
// 00090000xxxxxxxx (its online one, a Community Fix install without Ember). Ember's xlive names it 1000100010001000.
// The files are the same either way (every xlive protects the envelope's checksum by copying it), so the newest such
// save is the player's. Empty when the offline folder already has its save.dat or there is no other save.
inline std::filesystem::path CarryOverSource(const std::filesystem::path& documents) {
	std::error_code ec;
	const std::filesystem::path root = SaveRoot(documents);
	if (std::filesystem::is_regular_file(root / kOfflineFolder / L"save.dat", ec)) return {};
	std::filesystem::path best;
	std::filesystem::file_time_type bestTime{};
	for (std::filesystem::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
		const std::wstring name = it->path().filename().wstring();
		if (!it->is_directory(ec) || name == kOfflineFolder || !IsSaveFolderName(name)) continue;
		std::error_code timeError;
		const auto time = std::filesystem::last_write_time(it->path() / L"save.dat", timeError);
		if (timeError) continue;
		if (best.empty() || time > bestTime) best = it->path(), bestTime = time;
	}
	return best;
}

// Copies every file of `from` (save.dat, LIST and the 600 slot files) into the offline folder; a file already there is
// kept. The original is only read. False with `ec` on the first failure (what was copied stays: the game finds no
// save.dat until it is copied, and save.dat is copied last).
inline bool CarryOverSave(const std::filesystem::path& documents, const std::filesystem::path& from, std::error_code& ec) {
	const std::filesystem::path to = SaveRoot(documents) / kOfflineFolder;
	std::filesystem::create_directories(to, ec);
	if (ec) return false;
	bool sawSave = false;
	for (std::filesystem::directory_iterator it(from, ec), end; !ec && it != end; it.increment(ec)) {
		if (!it->is_regular_file(ec)) continue;
		if (it->path().filename() == L"save.dat") {
			sawSave = true;
			continue;
		}
		std::filesystem::copy_file(it->path(), to / it->path().filename(), std::filesystem::copy_options::skip_existing, ec);
		if (ec) return false;
	}
	if (ec) return false;
	if (sawSave) std::filesystem::copy_file(from / L"save.dat", to / L"save.dat", std::filesystem::copy_options::skip_existing, ec);
	return !ec && sawSave;
}

} // namespace sfxt::firststart
