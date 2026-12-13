// SFxT Ember's gem text (src/ember/SfxtGemText): the game's own wording composed from a gem's record. SheetOf, CategoryName
// and UnitLine over a fake lookup of the game's English strings; no game files are read (GameWords is not used).
#include <doctest/doctest.h>

#include "ember/SfxtGemText.hxx"
#include "ember/SfxtGems.hxx"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace sfxte;
using gemtext::GemLine;

namespace {

// The game's English strings the composer looks up, from a map rather than the game folder.
gemtext::Words WordsOf(std::map<std::string, std::string> table)
{
	return [table = std::move(table)](std::string_view key) -> std::optional<std::string> {
		const auto found = table.find(std::string(key));
		if (found == table.end()) return std::nullopt;
		return found->second;
	};
}

const gemtext::Words& English()
{
	static const gemtext::Words words = WordsOf({
		{"ID_GMC_NAM_0022", "Immense Power Lv.1"},
		{"ID_GMC_NAM_0023", "Immense Power Lv.2"},
		{"ID_GMC_NAM_0108", "Auto Block"},
		{"ID_GMC_NAM_1470", "Damage output "},
		{"ID_GMC_NAM_1472", "Damage absorbed"},
		{"ID_GMC_NAM_1474", "Vitality gradual restoration"},
		{"ID_GMC_NAM_1475", "Vitality restoration"},
		{"ID_GMC_NAM_1476", "Cross Gauge gradual restoration"},
		{"ID_GMC_NAM_1477", "Cross Gauge restoration"},
		{"ID_GMC_NAM_1480", "Movement speed"},
		{"ID_GMC_NAM_1600", "Connect with [NUMBER] normal moves."},
		{"ID_GMC_NAM_1100", "- - -"},
		{"ID_GMC_NAM_1450", "Block attacks automatically."},
		{"ID_GMC_NAM_1111", "Cross Gauge decreases by 2 blocks when activated."},
		{"ID_GMC_NAM_1203", "[GEM_TIME] sec."},
		{"ID_GMC_NAM_1471", "<img src='img://GEM_DEF' vspace='-8' width='32' height='32'> Incurred damage reduction"},
		{"ID_GMC_MNU_0200", "Boost Gem"},
		{"ID_GMC_MNU_0201", "Assist Gem"},
		{"ID_GMC_MNU_0402", "Slots Used"},
		{"ID_GMC_MNU_0404", "Attack"},
		{"ID_GMC_MNU_0407", "Vitality"},
	});
	return words;
}

// A copy of gem `id`'s record, for a test to change one field of.
gems::GemRecord CopyOf(std::uint16_t id)
{
	const gems::GemRecord* gem = gems::Find(id);
	REQUIRE(gem != nullptr);
	return *gem;
}

gemtext::GemSheet SheetOfGem(std::uint16_t id)
{
	return gemtext::SheetOf(CopyOf(id), English());
}

} // namespace

TEST_CASE("boost totals use HP or gauge bars, not percentages or per-second rates")
{
	const auto gradual = SheetOfGem(158);
	CHECK(gradual.effects == std::vector<GemLine>{{"Vitality gradual restoration +80 HP", false}});
	CHECK(gradual.duration == "10 sec.");
	CHECK(SheetOfGem(310).effects == std::vector<GemLine>{{"Vitality restoration +40 HP", false}});
	CHECK(SheetOfGem(258).effects == std::vector<GemLine>{{"Cross Gauge gradual restoration +0.5 bar", false}});
	CHECK(SheetOfGem(257).effects == std::vector<GemLine>{{"Cross Gauge gradual restoration +1 bar", false}});
	CHECK(SheetOfGem(281).effects == std::vector<GemLine>{{"Cross Gauge restoration +0.75 bar", false}});
	CHECK(SheetOfGem(82).effects == std::vector<GemLine>{{"Damage absorbed 80", false}});
}

TEST_CASE("a boost gem's sheet names it, gives its type and slots, its condition and effect, its duration and no penalty")
{
	const gemtext::GemSheet sheet = SheetOfGem(1);
	CHECK(sheet.name == "Immense Power Lv.1");
	CHECK(sheet.kind == "Boost Gem \xC2\xB7 Attack");
	CHECK(sheet.slots == "Slots Used 1");
	CHECK(sheet.condition == "Connect with 5 normal moves.");
	CHECK(sheet.effects == std::vector<GemLine>{{"Damage output +10%", false}});
	CHECK(sheet.duration == "20 sec.");
	CHECK(sheet.penalty.empty());
}

TEST_CASE("a gem's second effect lowers what it names, under the game's speed label where the exe's own is missing")
{
	const gemtext::GemSheet sheet = SheetOfGem(2);
	CHECK(sheet.effects == std::vector<GemLine>{{"Damage output +20%", false}, {"Movement speed -10%", true}});
	CHECK(sheet.duration == "15 sec.");
}

TEST_CASE("an assist gem's sheet says Assist Gem, and shows its effect and its cost as the game words them")
{
	const gemtext::GemSheet sheet = SheetOfGem(562);
	CHECK(sheet.name == "Auto Block");
	CHECK(sheet.kind == "Assist Gem");
	CHECK(sheet.slots == "Slots Used 3");
	CHECK(sheet.condition == "- - -");
	CHECK(sheet.effects == std::vector<GemLine>{{"Block attacks automatically.", false}});
	CHECK(sheet.duration.empty());
	CHECK(sheet.penalty == "Cross Gauge decreases by 2 blocks when activated.");
}

TEST_CASE("a line's markup is stripped before its rate is added")
{
	gems::GemRecord gem = CopyOf(1);
	gem.effects[0].textKey = "ID_GMC_NAM_1471";
	CHECK(gemtext::SheetOf(gem, English()).effects == std::vector<GemLine>{{"Incurred damage reduction +10%", false}});
	// A tag the text never closes stays as it is, with the spaces round the line gone.
	const gemtext::Words open = WordsOf({{"ID_GMC_NAM_1471", "  Reduction <img src='x'"}});
	gem.effects[0].display = 1;
	CHECK(gemtext::SheetOf(gem, open).effects == std::vector<GemLine>{{"Reduction <img src='x'", false}});
}

TEST_CASE("a rate in tenths of a percent shows a decimal only where it has one")
{
	gems::GemRecord gem = CopyOf(1);
	gem.effects[0].magnitude = 125;
	CHECK(gemtext::SheetOf(gem, English()).effects == std::vector<GemLine>{{"Damage output +12.5%", false}});
	gem.effects[0].magnitude = -5;
	CHECK(gemtext::SheetOf(gem, English()).effects == std::vector<GemLine>{{"Damage output -0.5%", true}});
}

TEST_CASE("a gem without a key, or whose key the files lack, shows its number")
{
	gems::GemRecord gem = CopyOf(1);
	gem.nameKey = "ID_GMC_NAM_9999";
	CHECK(gemtext::SheetOf(gem, English()).name == "Gem 1");
	gem.nameKey = "";
	CHECK(gemtext::SheetOf(gem, English()).name == "Gem 1");
}

TEST_CASE("a category has the game's word, and every assist gem the assist one")
{
	CHECK(gemtext::CategoryName(0, English()) == "Attack");
	CHECK(gemtext::CategoryName(3, English()) == "Vitality");
	CHECK(gemtext::CategoryName(gemtext::kAssistCategory, English()) == "Assist Gem");
	CHECK(gemtext::CategoryName(-1, English()).empty());
	CHECK(gemtext::CategoryName(gemtext::kCategories, English()).empty());
	CHECK(gemtext::CategoryOf(CopyOf(1)) == 0);
	CHECK(gemtext::CategoryOf(CopyOf(562)) == gemtext::kAssistCategory);
	gems::GemRecord boost = CopyOf(1);
	boost.category = 9; // a family the game's lists have no group for
	CHECK(gemtext::CategoryOf(boost) == gemtext::kAssistCategory - 1);
}

TEST_CASE("a unit's line lists its gems in order, and says No gems when it carries none")
{
	CHECK(gemtext::UnitLine({2, 1, gems::kNoGem, gems::kNoGem, gems::kNoGem}, English()) == "Immense Power Lv.2, Immense Power Lv.1");
	CHECK(gemtext::UnitLine(gems::kEmptyUnit, English()) == "No gems");
}

TEST_CASE("with no words at all a gem shows its number, its slots, and no condition, effect or cost")
{
	const gemtext::GemSheet boost = gemtext::SheetOf(CopyOf(1), WordsOf({}));
	CHECK(boost.name == "Gem 1");
	CHECK(boost.kind.empty());
	CHECK(boost.slots == "1");
	CHECK(boost.condition.empty());
	CHECK(boost.effects.empty());
	CHECK(boost.duration.empty());
	const gemtext::GemSheet assist = gemtext::SheetOf(CopyOf(562), WordsOf({}));
	CHECK(assist.kind.empty());
	CHECK(assist.penalty.empty());
	CHECK(gemtext::UnitLine({1, gems::kNoGem, gems::kNoGem, gems::kNoGem, gems::kNoGem}, WordsOf({})) == "Gem 1");
}
