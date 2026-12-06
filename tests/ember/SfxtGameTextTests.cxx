// The game's M4S text tables (src/ember/SfxtGameText): an entry count, key/value offsets counted from the table's rows,
// UTF-16LE values converted to UTF-8, the first of a duplicated key kept, and hostile bytes: a short header, an out-of
// range count, a table outside the buffer, an offset outside the buffer, an unterminated or non-ASCII key, an
// unterminated or over-long value.
#include <doctest/doctest.h>

#include "ArtFixtures.hxx"
#include "ember/SfxtGameText.hxx"

#include <cstdint>
#include <cstddef>
#include <cstring>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

using namespace sfxte::art;
using namespace sfxte::text;
using namespace art_fixtures;

namespace {

// The 24-byte header of every fixture: magic, "ENG", FE FF 18 00 01 00 00 00, then the count at 16 and the table's
// offset at 20, which the packer fills in.
constexpr std::uint8_t kHeader[24] = {'#', 'M', '4', 'S', '#', 'E', 'N', 'G', 0xFE, 0xFF, 0x18, 0x00,
	0x01, 0x00, 0x00, 0x00, 0, 0, 0, 0, 0, 0, 0, 0};

// UTF-16LE for the code units `units`, each little-endian, as a value's bytes.
Bytes Units(std::initializer_list<std::uint16_t> units)
{
	Bytes out;
	for (const std::uint16_t unit : units) {
		out.push_back(static_cast<std::uint8_t>(unit & 0xFF));
		out.push_back(static_cast<std::uint8_t>(unit >> 8));
	}
	return out;
}

// A value as the game writes it: the ASCII `text` as UTF-16LE, then the 0x0000 terminator.
Bytes Terminated(std::string_view text)
{
	Bytes out;
	for (const char c : text) {
		out.push_back(static_cast<std::uint8_t>(c));
		out.push_back(0);
	}
	out.push_back(0);
	out.push_back(0);
	return out;
}

// One row of a table: a key and its value's UTF-16LE bytes (Terminated, or whatever a test wants to write).
struct Row {
	std::string key;
	Bytes value;
};

// An M4S of `entries`: the header, the table (both offsets counted from their row), then each key (NUL-terminated) and
// its value, in table order. With `pad`, one spare byte is inserted before the last value, so the file seen so far ends
// at an odd length and that value lands at an odd absolute offset.
Bytes PackM4s(const std::vector<Row>& entries, bool pad = false)
{
	Bytes bytes(kHeader, kHeader + sizeof(kHeader));
	PutWord(bytes, 16, static_cast<std::uint32_t>(entries.size()));
	PutWord(bytes, 20, 24);
	std::vector<std::size_t> keyStarts(entries.size()), valueStarts(entries.size());
	std::size_t next = 24 + entries.size() * 8;
	for (std::size_t i = 0; i < entries.size(); ++i) {
		keyStarts[i] = next;
		next += entries[i].key.size() + 1;
		if (pad && i + 1 == entries.size()) ++next;
		valueStarts[i] = next;
		next += entries[i].value.size();
	}
	bytes.resize(next, 0);
	for (std::size_t i = 0; i < entries.size(); ++i) {
		const std::size_t row = 24 + i * 8;
		PutWord(bytes, row, static_cast<std::uint32_t>(keyStarts[i] - row));
		PutWord(bytes, row + 4, static_cast<std::uint32_t>(valueStarts[i] - row));
		if (!entries[i].key.empty()) std::memcpy(bytes.data() + keyStarts[i], entries[i].key.data(), entries[i].key.size());
		if (!entries[i].value.empty()) std::memcpy(bytes.data() + valueStarts[i], entries[i].value.data(), entries[i].value.size());
	}
	return bytes;
}

ArchiveError ErrorOf(const Result<Strings>& result)
{
	REQUIRE(std::holds_alternative<ArchiveError>(result));
	return std::get<ArchiveError>(result);
}

// The value a one-row table holding `value` reads back as.
std::string ValueRead(const Bytes& value)
{
	const auto parsed = Strings::Parse(PackM4s({{"ID_TEXT_001", value}}));
	REQUIRE(std::holds_alternative<Strings>(parsed));
	const std::optional<std::string_view> found = std::get<Strings>(parsed).Find("ID_TEXT_001");
	REQUIRE(found.has_value());
	return std::string(*found);
}

} // namespace

TEST_CASE("an M4S's entries round-trip")
{
	const Bytes bytes = PackM4s({{"ID_GMC_NAM_0022", Terminated("Hello [NUMBER]")},
		{"ID_GMC_NAM_0023", Terminated("[GEM_TIME] <img src='img://GEM_ATK' vspace='-8' width='32' height='32'>")}});
	auto parsed = Strings::Parse(bytes);
	REQUIRE(std::holds_alternative<Strings>(parsed));
	const Strings& strings = std::get<Strings>(parsed);
	CHECK(strings.Size() == 2);
	REQUIRE(strings.Find("ID_GMC_NAM_0022"));
	CHECK(*strings.Find("ID_GMC_NAM_0022") == "Hello [NUMBER]");
	CHECK(*strings.Find("ID_GMC_NAM_0023") == "[GEM_TIME] <img src='img://GEM_ATK' vspace='-8' width='32' height='32'>");
	CHECK_FALSE(strings.Find("ID_GMC_NAM_0024"));
}

TEST_CASE("non-ASCII values and surrogate pairs read as UTF-8")
{
	// U+3072 and U+3078 (hiragana), U+20AC (the euro sign) and U+1F600 (a face, the pair D83D DE00).
	CHECK(ValueRead(Units({0x3072, 0x3078, 0x20AC, 0xD83D, 0xDE00, 0})) == "\xE3\x81\xB2\xE3\x81\xB8\xE2\x82\xAC\xF0\x9F\x98\x80");
	CHECK(ValueRead(Units({0x00E9, 0})) == "\xC3\xA9");
}

TEST_CASE("a surrogate without its partner reads as U+FFFD, and what follows it is kept")
{
	const std::string replacement = "\xEF\xBF\xBD";
	const std::string face = "\xF0\x9F\x98\x80";
	CHECK(ValueRead(Units({0xD83D, 0})) == replacement);                            // a high one at the end
	CHECK(ValueRead(Units({0xD83D, 'a', 0})) == replacement + "a");                 // a high one, then a plain unit
	CHECK(ValueRead(Units({0xD83D, 0xD83D, 0xDE00, 0})) == replacement + face);     // two highs, then the pair
	CHECK(ValueRead(Units({0xDE00, 'a', 0})) == replacement + "a");                 // a stray low
	CHECK(ValueRead(Units({'a', 0xDE00, 0xD83D, 0xDE00, 0})) == "a" + replacement + face);
}

TEST_CASE("a value at an odd absolute offset round-trips")
{
	const Bytes bytes = PackM4s({{"ID_ODD_001", Terminated("odd")}, {"ID_ODD_002", Terminated("odd too")}}, true);
	auto parsed = Strings::Parse(bytes);
	REQUIRE(std::holds_alternative<Strings>(parsed));
	const Strings& strings = std::get<Strings>(parsed);
	CHECK(*strings.Find("ID_ODD_001") == "odd");
	CHECK(*strings.Find("ID_ODD_002") == "odd too");
}

TEST_CASE("an empty value and an empty key are read, not refused")
{
	CHECK(ValueRead(Units({0})).empty());
	const auto parsed = Strings::Parse(PackM4s({{"", Terminated("x")}}));
	REQUIRE(std::holds_alternative<Strings>(parsed));
	REQUIRE(std::get<Strings>(parsed).Find(""));
	CHECK(*std::get<Strings>(parsed).Find("") == "x");
}

TEST_CASE("a missing key is nullopt")
{
	const Bytes bytes = PackM4s({{"ID_GMC_NAM_0022", Terminated("x")}});
	auto parsed = Strings::Parse(bytes);
	REQUIRE(std::holds_alternative<Strings>(parsed));
	CHECK_FALSE(std::get<Strings>(parsed).Find("ID_GMC_NAM_0023"));
}

TEST_CASE("a duplicate key keeps the first value")
{
	const Bytes bytes = PackM4s({{"ID_DUP_001", Terminated("first")}, {"ID_DUP_001", Terminated("second")}});
	auto parsed = Strings::Parse(bytes);
	REQUIRE(std::holds_alternative<Strings>(parsed));
	const Strings& strings = std::get<Strings>(parsed);
	CHECK(strings.Size() == 1);
	CHECK(*strings.Find("ID_DUP_001") == "first");
}

TEST_CASE("hostile M4S bytes are refused")
{
	const Bytes good = PackM4s({{"ID_GMC_NAM_0022", Terminated("x")}});
	struct Hostile {
		const char* what;
		Bytes bytes;
		ArchiveError error;
	};
	const auto withWord = [&](std::size_t at, std::uint32_t word) {
		Bytes bytes = good;
		PutWord(bytes, at, word);
		return bytes;
	};
	Bytes wrongMagic = good;
	wrongMagic[0] = 'X';
	const std::vector<Hostile> cases = {
		{"wrong magic", wrongMagic, ArchiveError::NotAnArchive},
		{"nothing", {}, ArchiveError::NotAnArchive},
		{"shorter than its header", Bytes(good.begin(), good.begin() + 8), ArchiveError::Corrupt},
		{"a count over kMaxEntries", withWord(16, static_cast<std::uint32_t>(sfxte::text::kMaxEntries + 1)), ArchiveError::Corrupt},
		{"a count of rows the buffer does not have", withWord(16, 2), ArchiveError::Corrupt},
		{"a table past the end", withWord(20, static_cast<std::uint32_t>(good.size() + 1)), ArchiveError::Corrupt},
		{"a table inside the header", withWord(20, 20), ArchiveError::Corrupt},
		{"a key offset past the end", withWord(24, static_cast<std::uint32_t>(good.size() + 4)), ArchiveError::Corrupt},
		{"a value offset past the end", withWord(28, static_cast<std::uint32_t>(good.size() + 4)), ArchiveError::Corrupt},
		{"an offset that would wrap", withWord(28, 0xFFFFFFFFu), ArchiveError::Corrupt},
		{"a key with no NUL within kMaxKeyBytes", PackM4s({{std::string(kMaxKeyBytes, 'a'), Terminated("x")}}), ArchiveError::Corrupt},
		{"a non-ASCII key", PackM4s({{"ID_GMC_NAM_0\xC3", Terminated("x")}}), ArchiveError::Corrupt},
		{"a value with no terminator before the end", PackM4s({{"ID_GMC_NAM_0022", Units({'a', 'b', 'c'})}}), ArchiveError::Corrupt},
		{"a value over kMaxValueUnits", PackM4s({{"ID_GMC_NAM_0022", Bytes((kMaxValueUnits + 1) * 2, 0x41)}}), ArchiveError::Corrupt},
	};
	for (const Hostile& hostile : cases) {
		INFO(hostile.what);
		CHECK(ErrorOf(Strings::Parse(hostile.bytes)) == hostile.error);
	}
}

TEST_CASE("a key and a value at their longest are read")
{
	const std::string key(kMaxKeyBytes - 1, 'k');
	Bytes value(kMaxValueUnits * 2, 0x41); // kMaxValueUnits units of U+4141
	value.push_back(0);
	value.push_back(0);
	const auto parsed = Strings::Parse(PackM4s({{key, value}}));
	REQUIRE(std::holds_alternative<Strings>(parsed));
	const std::optional<std::string_view> found = std::get<Strings>(parsed).Find(key);
	REQUIRE(found.has_value());
	CHECK(found->size() == kMaxValueUnits * 3); // each unit is three bytes of UTF-8
}

TEST_CASE("ReadStrings reads the patch layer over the resource layer")
{
	GameFolder game;
	game.Write("resource", "ENG/text/gmc.m4s", PackM4s({{"ID_READ_001", Terminated("from resource")}}));
	const auto fromResource = ReadStrings(game.Root(), "ENG", "text/gmc.m4s");
	REQUIRE(std::holds_alternative<Strings>(fromResource));
	CHECK(*std::get<Strings>(fromResource).Find("ID_READ_001") == "from resource");

	game.Write("patch", "ENG/text/gmc.m4s", PackM4s({{"ID_READ_001", Terminated("from patch")}}));
	const auto fromPatch = ReadStrings(game.Root(), "ENG", "text/gmc.m4s");
	REQUIRE(std::holds_alternative<Strings>(fromPatch));
	CHECK(*std::get<Strings>(fromPatch).Find("ID_READ_001") == "from patch");

	CHECK(ErrorOf(ReadStrings(game.Root(), "ENG", "text/absent.m4s")) == ArchiveError::Missing);
	game.Write("patch", "ENG/text/bad.m4s", Text("not an m4s"));
	CHECK(ErrorOf(ReadStrings(game.Root(), "ENG", "text/bad.m4s")) == ArchiveError::NotAnArchive);
}
