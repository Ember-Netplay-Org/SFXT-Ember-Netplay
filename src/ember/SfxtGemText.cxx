// A gem in the game's own words (SfxtGemText.hxx).
#include "ember/SfxtGemText.hxx"

#include "ember/SfxtGameText.hxx"
#include "game/ModulePlace.hxx"
#include "sfxt/Sfxt.hxx"

#include <algorithm>
#include <array>
#include <cstdio>
#include <filesystem>
#include <optional>
#include <string_view>
#include <variant>
#include <vector>

namespace sfxte::gemtext {

namespace {

// gem_menu.m4s: the type names, the boost categories (0 attack .. 4 Cross Gauge) and "Slots Used".
constexpr const char* kBoostGem = "ID_GMC_MNU_0200";
constexpr const char* kAssistGem = "ID_GMC_MNU_0201";
constexpr std::array<const char*, kAssistCategory> kCategoryKeys = {"ID_GMC_MNU_0404", "ID_GMC_MNU_0405", "ID_GMC_MNU_0406",
	"ID_GMC_MNU_0407", "ID_GMC_MNU_0408"};
constexpr const char* kSlotsUsed = "ID_GMC_MNU_0402";
// gem_info.m4s: a boost's duration.
constexpr const char* kDuration = "ID_GMC_NAM_1203";
// The exe labels effect type 3 (speed: the Divine Speed gems) 1473, which no text file has; the files' speed label is
// 1480 ("Movement speed"), which nothing else names.
constexpr std::string_view kMissingSpeedLabel = "ID_GMC_NAM_1473";
constexpr std::string_view kSpeedLabel = "ID_GMC_NAM_1480";
// How a line shows its number (GemEffect::display, GemPenalty::display).
constexpr int kShownAsRate = 2;
constexpr int kFramesPerSecond = 60;

std::string Replaced(std::string text, std::string_view mark, const std::string& with)
{
	if (const std::size_t at = text.find(mark); at != std::string::npos) text.replace(at, mark.size(), with);
	return text;
}

// The game's markup (<img ...>) out, and the spaces it leaves at the ends.
std::string Plain(std::string text)
{
	for (std::size_t open = text.find('<'); open != std::string::npos; open = text.find('<', open)) {
		const std::size_t close = text.find('>', open);
		if (close == std::string::npos) break;
		text.erase(open, close - open + 1);
	}
	const std::size_t first = text.find_first_not_of(' ');
	if (first == std::string::npos) return {};
	return text.substr(first, text.find_last_not_of(' ') - first + 1);
}

std::string Word(const Words& words, std::string_view key)
{
	const std::optional<std::string> found = words(key);
	return found ? Plain(*found) : std::string();
}

// `first` and `second` with `separator` between them; whichever the files lack leaves the other alone.
std::string Joined(const std::string& first, const char* separator, const std::string& second)
{
	return first.empty() || second.empty() ? first + second : first + separator + second;
}

// A rate in tenths of a percent, as the game's lists show it: "10", "12.5".
std::string Rate(int tenths)
{
	char text[16];
	const int whole = tenths < 0 ? -tenths : tenths;
	if (whole % 10 == 0) std::snprintf(text, sizeof text, "%d", whole / 10);
	else std::snprintf(text, sizeof text, "%d.%d", whole / 10, whole % 10);
	return text;
}

// Boost and assist types share numbers but not units. A gradual recovery's
// magnitude is its total, not a rate. Team status counts 400 gauge points per bar.
std::string EffectLine(gems::GemKind kind, const gems::GemEffect& effect, const Words& words)
{
	std::string_view key = effect.textKey;
	if (key == kMissingSpeedLabel) key = kSpeedLabel;
	const std::string label = Word(words, key);
	if (label.empty()) return {};
	const int amount = effect.magnitude;
	if (effect.display == kShownAsRate) return label + (amount < 0 ? " -" : " +") + Rate(amount) + "%";
	if (kind != gems::GemKind::Boost) return label;
	switch (effect.type) {
	case 2: return label + " " + std::to_string(amount); // damage absorbed before the shield breaks
	case 4: case 5: return label + " +" + std::to_string(amount) + " HP";
	case 8: case 9: {
		constexpr int perBar = 400;
		char value[24];
		std::snprintf(value, sizeof value, " +%.4g bar%s", static_cast<double>(amount) / perBar, amount > perBar ? "s" : "");
		return label + value;
	}
	default: return label;
	}
}

std::string NameOf(const gems::GemRecord& gem, const Words& words)
{
	std::string name = Word(words, gem.nameKey);
	return name.empty() ? "Gem " + std::to_string(gem.number) : name;
}

} // namespace

GemSheet SheetOf(const gems::GemRecord& gem, const Words& words)
{
	GemSheet sheet;
	sheet.name = NameOf(gem, words);
	const int category = CategoryOf(gem);
	sheet.kind = category == kAssistCategory ? CategoryName(category, words) :
		Joined(Word(words, kBoostGem), kSeparator, CategoryName(category, words));
	sheet.slots = Joined(Word(words, kSlotsUsed), " ", std::to_string(gem.slots));
	sheet.condition = Replaced(Word(words, gem.condition.textKey), "[NUMBER]", std::to_string(gem.condition.count));
	for (const gems::GemEffect& effect : gem.effects) {
		if (effect.type == -1) continue;
		if (std::string line = EffectLine(gem.kind, effect, words); !line.empty()) sheet.effects.push_back({std::move(line), effect.magnitude < 0});
	}
	if (gem.durationFrames > 0)
		sheet.duration = Replaced(Word(words, kDuration), "[GEM_TIME]", std::to_string(gem.durationFrames / kFramesPerSecond));
	if (*gem.penalty.textKey) {
		const std::string line = Word(words, gem.penalty.textKey);
		sheet.penalty = gem.penalty.display == kShownAsRate ? Replaced(line, "[NUMBER]", Rate(gem.penalty.amount)) : line;
	}
	return sheet;
}

int CategoryOf(const gems::GemRecord& gem)
{
	return gem.kind == gems::GemKind::Assist ? kAssistCategory : std::clamp(gem.category, 0, kAssistCategory - 1);
}

std::string CategoryName(int category, const Words& words)
{
	if (category == kAssistCategory) return Word(words, kAssistGem);
	if (category < 0 || category >= kAssistCategory) return {};
	return Word(words, kCategoryKeys[static_cast<std::size_t>(category)]);
}

const Words& GameWords()
{
	static const Words words = [] {
		const std::filesystem::path root(sfxt::game::GameFolder());
		std::vector<text::Strings> files;
		for (const char* file : {"ui/gem_customize/gem.m4s", "ui/gem_customize/gem_info.m4s", "ui/gem_customize/gem_menu.m4s"}) {
			art::Result<text::Strings> read = text::ReadStrings(root, "ENG", file);
			if (text::Strings* strings = std::get_if<text::Strings>(&read)) files.push_back(std::move(*strings));
			else sfxt::Log("gems: the game's %s could not be read: gems show their numbers", file);
		}
		return Words([files = std::move(files)](std::string_view key) -> std::optional<std::string> {
			for (const text::Strings& strings : files)
				if (const std::optional<std::string_view> found = strings.Find(key)) return std::string(*found);
			return std::nullopt;
		});
	}();
	return words;
}

std::string UnitLine(const gems::Unit& unit, const Words& words)
{
	std::string line;
	for (const std::uint16_t id : unit) {
		if (const gems::GemRecord* gem = gems::Find(id)) line += (line.empty() ? "" : ", ") + NameOf(*gem, words);
	}
	return line.empty() ? std::string("No gems") : line;
}

} // namespace sfxte::gemtext
