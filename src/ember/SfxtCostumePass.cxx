#include "ember/SfxtCostumePass.hxx"

#include <charconv>

namespace sfxte::costumes {

std::string FileName(const LookKey& key)
{
	return key.fighter + "-" + std::to_string(key.costume + 1) + ".png";
}

std::string WriteStamp(const CacheStamp& stamp)
{
	return stamp.gameData + "\n" + std::to_string(stamp.format) + "\n";
}

std::optional<CacheStamp> ReadStamp(std::string_view text)
{
	const std::size_t first = text.find('\n');
	if (first == std::string_view::npos || first == 0) return std::nullopt;
	const std::string_view rest = text.substr(first + 1);
	const std::string_view number = rest.substr(0, rest.find('\n'));
	CacheStamp stamp{std::string(text.substr(0, first)), 0};
	const auto [end, error] = std::from_chars(number.data(), number.data() + number.size(), stamp.format);
	if (error != std::errc() || end != number.data() + number.size() || number.empty()) return std::nullopt;
	return stamp;
}

} // namespace sfxte::costumes
