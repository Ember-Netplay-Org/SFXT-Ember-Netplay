#include "ember/SfxtLookStamp.hxx"

#include <charconv>

namespace sfxte::costumes {

namespace {

constexpr char kHex[] = "0123456789abcdef";
constexpr std::size_t kCodeLetters = 3;

std::string OwnStem(const LookKey& key)
{
	return key.fighter + "-" + std::to_string(key.costume + 1);
}

std::optional<int> HexDigit(char c)
{
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	return std::nullopt;
}

// "c2-0a0b...": slot 1 and its ten ids.
std::optional<CustomLook> CustomOf(std::string_view text)
{
	constexpr std::size_t kIdsAt = 3;
	if (text.size() != kIdsAt + 2 * sfxt::game::kPaletteClusters || text[0] != 'c' || text[2] != '-' || text[1] < '1' ||
		text[1] >= '1' + looks::kCustomSlots)
		return std::nullopt;
	CustomLook custom{text[1] - '1'};
	for (std::size_t i = 0; i < custom.ids.size(); ++i) {
		const std::optional<int> high = HexDigit(text[kIdsAt + 2 * i]), low = HexDigit(text[kIdsAt + 2 * i + 1]);
		if (!high || !low || *high * 16 + *low > sfxt::game::kMaxPaletteId) return std::nullopt;
		custom.ids[i] = static_cast<std::uint8_t>(*high * 16 + *low);
	}
	return custom;
}

} // namespace

std::string FileName(const LookKey& key)
{
	if (!key.custom) return OwnStem(key) + ".png";
	std::string name = *SlotPrefix(key);
	for (const std::uint8_t id : key.custom->ids) {
		name += kHex[id >> 4];
		name += kHex[id & 0xF];
	}
	return name + ".png";
}

std::optional<std::string> SlotPrefix(const LookKey& key)
{
	if (!key.custom) return std::nullopt;
	return OwnStem(key) + "-c" + std::to_string(key.custom->slot + 1) + "-";
}

std::optional<LookKey> KeyOfStem(std::string_view stem)
{
	// "RYU-1", then "-c2-<ids>" for a custom slot's.
	constexpr std::size_t kOwn = kCodeLetters + 2;
	if (stem.size() < kOwn || stem[kCodeLetters] != '-' || stem[kOwn - 1] < '1' || stem[kOwn - 1] > '3') return std::nullopt;
	for (std::size_t i = 0; i < kCodeLetters; ++i)
		if (!((stem[i] >= 'A' && stem[i] <= 'Z') || (stem[i] >= '0' && stem[i] <= '9'))) return std::nullopt;
	LookKey key{std::string(stem.substr(0, kCodeLetters)), stem[kOwn - 1] - '1'};
	if (stem.size() == kOwn) return key;
	if (stem[kOwn] != '-') return std::nullopt;
	key.custom = CustomOf(stem.substr(kOwn + 1));
	if (!key.custom) return std::nullopt;
	return key;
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
