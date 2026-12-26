// The custom fighters' data hash (CustomFighterData.hxx).
#include "CustomFighterData.hxx"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string_view>

namespace sfxt::customdata {
namespace {

namespace fs = std::filesystem;

// FNV-1a, as the game data fingerprint's other parts (GameData.cxx, patch::Fingerprint): it only has to tell honest
// copies apart.
struct Fnv {
	std::uint64_t value = 1469598103934665603ull;
	void Add(const void* data, std::size_t size)
	{
		const auto* bytes = static_cast<const unsigned char*>(data);
		for (std::size_t i = 0; i < size; ++i) value = (value ^ bytes[i]) * 1099511628211ull;
	}
	void Add(std::string_view text)
	{
		Add(text.data(), text.size());
		Add("", 1); // the text's end: "ab" + "c" is not "a" + "bc"
	}
	void Add(std::uint64_t number)
	{
		unsigned char bytes[8];
		for (int i = 0; i < 8; ++i) bytes[i] = static_cast<unsigned char>(number >> (8 * i));
		Add(bytes, sizeof bytes);
	}
};

struct Found {
	std::string key; // the path from the game folder: lower case, backslashes
	fs::path path;
	std::uint64_t size = 0;
	bool unreadable = false; // its size was refused
};

// A path from the game folder as a key: backslashes, A to Z in lower case; a character that is not ASCII as its two bytes.
std::string KeyOf(const fs::path& game, const fs::path& path)
{
	std::string key;
	for (const wchar_t c : path.lexically_relative(game).generic_wstring()) {
		if (c == L'/') key += '\\';
		else if (c >= L'A' && c <= L'Z') key += static_cast<char>(c + 32);
		else if (c < 0x80) key += static_cast<char>(c);
		else (key += static_cast<char>(c >> 8)) += static_cast<char>(c & 0xFF);
	}
	return key;
}

// Every file under `folder`, if it is one; false when its listing stopped at an error.
bool Collect(const fs::path& game, const fs::path& folder, std::vector<Found>& found)
{
	std::error_code failed;
	if (!fs::is_directory(folder, failed)) return true;
	for (fs::recursive_directory_iterator at(folder, fs::directory_options::skip_permission_denied, failed), end; !failed && at != end; at.increment(failed)) {
		std::error_code unreadable;
		if (!at->is_regular_file(unreadable)) continue;
		const std::uintmax_t size = at->file_size(unreadable);
		found.push_back({KeyOf(game, at->path()), at->path(), unreadable ? 0 : static_cast<std::uint64_t>(size), static_cast<bool>(unreadable)});
	}
	return !failed;
}

// The moves, the commands and the voice cues: what a battle's frames read.
bool HashedByBytes(const std::string& key)
{
	for (const std::string_view extension : {".bac", ".bcm", ".acb"})
		if (key.size() >= extension.size() && key.compare(key.size() - extension.size(), extension.size(), extension) == 0) return true;
	return false;
}

// False when the file could not be opened or stopped before its end.
bool AddBytes(Fnv& hash, const fs::path& path)
{
	std::ifstream in(path, std::ios::binary);
	if (!in) return false;
	char buffer[16384];
	while (in) {
		in.read(buffer, sizeof buffer);
		hash.Add(buffer, static_cast<std::size_t>(in.gcount()));
	}
	return in.eof();
}

} // namespace

std::uint64_t Hash(const std::wstring& game, const std::vector<std::string>& codes, std::vector<std::string>* unreadable)
{
	const auto note = [unreadable](const std::string& key) {
		if (unreadable) unreadable->push_back(key);
	};
	const fs::path root(game);
	Fnv hash;
	for (const std::string& code : codes) {
		std::vector<Found> found;
		for (const wchar_t* tree : {L"patch", L"resource", L"stream"}) {
			const fs::path battle = root / tree / L"CMN" / L"battle";
			if (!Collect(root, battle / L"chara" / code, found)) note(KeyOf(root, battle / L"chara" / code));
			std::error_code failed;
			for (fs::directory_iterator at(battle / L"regulation", failed), end; !failed && at != end; at.increment(failed))
				if (!Collect(root, at->path() / code, found)) note(KeyOf(root, at->path() / code));
		}
		std::sort(found.begin(), found.end(), [](const Found& a, const Found& b) { return a.key < b.key; });
		hash.Add(code);
		hash.Add(static_cast<std::uint64_t>(found.size()));
		for (const Found& file : found) {
			hash.Add(file.key);
			hash.Add(file.size);
			if (file.unreadable || (HashedByBytes(file.key) && !AddBytes(hash, file.path))) note(file.key);
		}
	}
	return hash.value;
}

} // namespace sfxt::customdata
