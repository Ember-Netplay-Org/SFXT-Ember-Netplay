#include "ember/SfxtArtFiles.hxx"

#include <algorithm>
#include <map>
#include <string>
#include <system_error>

namespace sfxte::art {

namespace {

constexpr Layer kSearchOrder[] = {Layer::Patch, Layer::Resource};

bool SafeRelative(std::string_view relative)
{
	if (relative.empty() || relative.front() == '/') return false;
	const bool plain = std::all_of(relative.begin(), relative.end(), [](char c) {
		return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '.' ||
			c == '-' || c == '/';
	});
	if (!plain) return false;
	// No part may be "." or "..".
	for (std::size_t start = 0; start <= relative.size();) {
		const std::size_t end = std::min(relative.find('/', start), relative.size());
		const std::string_view part = relative.substr(start, end - start);
		if (part.empty() || part == "." || part == "..") return false;
		start = end + 1;
	}
	return true;
}

std::filesystem::path InLayer(const std::filesystem::path& gameRoot, Layer layer, std::string_view relative)
{
	return gameRoot / LayerFolder(layer) / std::filesystem::path(std::string(relative));
}

bool IsRegularFile(const std::filesystem::path& path)
{
	std::error_code error;
	return std::filesystem::is_regular_file(path, error) && !error;
}

// The file name, if it is ASCII: no game file has another character in its name.
std::optional<std::string> AsciiName(const std::filesystem::path& path)
{
	const auto native = path.filename().native();
	if (!std::all_of(native.begin(), native.end(), [](auto c) { return c > 0 && c < 0x80; })) return std::nullopt;
	std::string name;
	for (const auto c : native) name.push_back(static_cast<char>(c));
	return name;
}

} // namespace

const char* LayerFolder(Layer layer)
{
	return layer == Layer::Patch ? "patch" : "resource";
}

std::optional<GameFile> Locate(const std::filesystem::path& gameRoot, std::string_view relative)
{
	if (!SafeRelative(relative)) return std::nullopt;
	for (const Layer layer : kSearchOrder) {
		auto path = InLayer(gameRoot, layer, relative);
		if (IsRegularFile(path)) return GameFile{std::move(path), layer};
	}
	return std::nullopt;
}

std::vector<GameFile> FilesIn(const std::filesystem::path& gameRoot, std::string_view relative)
{
	std::map<std::string, GameFile> byName;
	if (!SafeRelative(relative)) return {};
	for (const Layer layer : kSearchOrder) {
		std::error_code error;
		std::filesystem::directory_iterator it(InLayer(gameRoot, layer, relative), error), end;
		for (; !error && it != end; it.increment(error)) {
			auto name = AsciiName(it->path());
			if (!name || byName.count(*name) || !IsRegularFile(it->path())) continue;
			byName.emplace(std::move(*name), GameFile{it->path(), layer});
		}
	}
	std::vector<GameFile> files;
	files.reserve(byName.size());
	for (auto& [name, file] : byName) files.push_back(std::move(file));
	return files;
}

} // namespace sfxte::art
