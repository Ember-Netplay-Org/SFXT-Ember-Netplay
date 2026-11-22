// The name book (replay names, research sfxt-replay-names 2026-11-22): the names of the players this PC has met, by
// XUID, so XUserFindUsers (5377) can name a saved replay's players offline and after a restart. Replays store XUIDs
// only; the game's XUID -> gamertag cache (C 0x11CAEC4) is filled by 5377 alone.
//
// Local only: the file `names.tsv` in Ember's data folder (I11), one `xuid<TAB>name<TAB>last seen` line per player
// (16 hex digits, the name as the room gave it, Unix seconds). Nothing is sent anywhere. At most kNameBookCap
// players: the oldest seen goes first. Written whenever a player or a name is new (a temporary file, then a replace),
// so a crash keeps the last good copy. Thread-safe: the link's thread notes, the game's thread finds.
#pragma once

#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>

namespace xlive {

constexpr size_t kNameBookCap = 1000;   // the game's cache holds 1000 names too (C 0x5410D0)

class NameBook {
public:
	// Reads the file (a missing or unreadable one is an empty book) and writes there from now on. Without Open the
	// book lives in memory only (the tests, a missing data folder).
	void Open(const std::wstring& path);

	// A player seen now, under this name. Returns true when the book changed on disk (a new player or a new name).
	bool Note(uint64_t xuid, const std::string& name, int64_t now);
	std::optional<std::string> Find(uint64_t xuid) const;
	// The latest seen player of that name (ASCII, case ignored), for "Search by Gamertag".
	std::optional<uint64_t> FindByName(const std::string& name) const;
	size_t Size() const;

	// The file's text and its parse, for the tests: lines that do not parse are skipped.
	std::string Text() const;
	void Parse(const std::string& text);

private:
	struct Entry {
		std::string name;
		int64_t seen = 0;
	};
	void DropOldest();
	std::string TextLocked() const;
	void Save() const;

	mutable std::mutex lock_;
	std::wstring path_;
	std::unordered_map<uint64_t, Entry> entries_;
};

// A name the book (and FIND_USER_INFO's 16 bytes) can keep: 1..15 printable ASCII characters.
bool IsBookName(const std::string& name);

} // namespace xlive
