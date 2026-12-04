// The costume pictures on disk (SfxtLookCache.hxx).
#include "ember/SfxtLookCache.hxx"

#include "ember/SfxtRoster.hxx"
#include "sfxt/GameData.hxx"
#include "sfxt/Sfxt.hxx"

#include "netplay/SettingsStore.hxx"

#include <fstream>
#include <iterator>
#include <set>
#include <system_error>

namespace sfxte::costumes {

namespace {

namespace fs = std::filesystem;

std::set<std::string> s_present; // the picture files in the folder

fs::path Folder()
{
	return fs::path(sf4e::netplay::SettingsStore::DefaultDirectory()) / L"looks";
}

std::string ReadText(const fs::path& file)
{
	std::ifstream in(file, std::ios::binary);
	return std::string(std::istreambuf_iterator<char>(in), {});
}

std::uintmax_t FolderBytes()
{
	std::uintmax_t bytes = 0;
	std::error_code error;
	for (const auto& entry : fs::directory_iterator(Folder(), error)) bytes += entry.is_regular_file(error) ? entry.file_size(error) : 0;
	return bytes;
}

} // namespace

std::optional<CacheStamp> GameStamp()
{
	const std::string* data = sfxt::ReadDataFingerprint();
	if (!data) return std::nullopt;
	return CacheStamp{*data + "|" + roster::Fingerprint(), kPictureFormat};
}

void OpenLooks(const CacheStamp& stamp)
{
	std::error_code error;
	const fs::path folder = Folder();
	if (ReadStamp(ReadText(folder / L"stamp.txt")) != stamp) {
		fs::remove_all(folder, error);
		fs::create_directories(folder, error);
		std::ofstream(folder / L"stamp.txt", std::ios::binary) << WriteStamp(stamp);
		sfxt::Log("costumes: the pictures' folder is new for this game data (format %d)", stamp.format);
	}
	s_present.clear();
	for (const auto& entry : fs::directory_iterator(folder, error))
		if (entry.path().extension() == L".png") s_present.insert(entry.path().filename().string());
}

bool HasPicture(const LookKey& key)
{
	return s_present.count(FileName(key)) != 0;
}

std::optional<fs::path> PictureFile(int fighter, int costume)
{
	const roster::Fighter* entry = roster::FighterAt(fighter);
	if (!entry || !HasPicture({entry->code, costume})) return std::nullopt;
	return Folder() / FileName({entry->code, costume});
}

bool WritePicture(const LookKey& key, const sfxt::preview::Bgra& picture, std::string* why)
{
	if (FolderBytes() >= kFolderLimit) {
		*why = "the pictures' folder is full";
		return false;
	}
	const std::vector<std::uint8_t> png = sfxt::preview::EncodePng(picture);
	std::ofstream out(Folder() / FileName(key), std::ios::binary);
	out.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
	if (png.empty() || !out.good()) {
		*why = "the file could not be written";
		return false;
	}
	s_present.insert(FileName(key));
	return true;
}

std::size_t PictureCount()
{
	return s_present.size();
}

} // namespace sfxte::costumes
