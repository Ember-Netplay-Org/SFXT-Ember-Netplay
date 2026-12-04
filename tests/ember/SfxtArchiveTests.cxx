// The game's containers (src/ember/SfxtArchive): #EMB entries and names, #EMZ expansion, DDS headers, the bounded
// file read, and hostile bytes: every header field out of range, every cut of an archive and many flipped bytes are
// refused or parsed into entries that lie inside the buffer, never read past it.
#include <doctest/doctest.h>

#include "ArtFixtures.hxx"
#include "ember/SfxtArchive.hxx"

#include <string>

using namespace sfxte::art;
using namespace art_fixtures;

namespace {

ArchiveError ErrorOf(const Result<Emb>& result)
{
	REQUIRE(std::holds_alternative<ArchiveError>(result));
	return std::get<ArchiveError>(result);
}

Bytes Sample()
{
	return PackEmb({{"ws_face00_RYU.dds", MakeDds(8, 8, "DXT5")}, {"_chara_face.gfx", Text("CFX\n")}, {"empty", {}}});
}

bool InsideEveryEntry(const Emb& emb)
{
	for (const EmbEntry& entry : emb.Entries())
		if (emb.Data(entry).size() != entry.size) return false;
	return true;
}

} // namespace

TEST_CASE("an #EMB's entries, names and data")
{
	const Bytes bytes = Sample();
	auto parsed = Emb::Parse(bytes);
	REQUIRE(std::holds_alternative<Emb>(parsed));
	const Emb& emb = std::get<Emb>(parsed);
	REQUIRE(emb.Entries().size() == 3);
	CHECK(emb.Entries()[0].name == "ws_face00_RYU.dds");
	CHECK(emb.Entries()[1].name == "_chara_face.gfx");
	const EmbEntry* gfx = emb.Find("_chara_face.gfx");
	REQUIRE(gfx);
	const auto data = emb.Data(*gfx);
	CHECK(std::string(data.begin(), data.end()) == "CFX\n");
	CHECK(emb.Find("empty")->size == 0);
	CHECK_FALSE(emb.Find("ws_face00_RYU"));
	// An entry that is not this archive's yields nothing.
	CHECK(emb.Data(EmbEntry{"x", bytes.size(), 1}).empty());
}

TEST_CASE("an #EMB without a names table has unnamed entries")
{
	auto parsed = Emb::Parse(PackEmb({{"a", Text("one")}, {"b", Text("two")}}, false));
	REQUIRE(std::holds_alternative<Emb>(parsed));
	const Emb& emb = std::get<Emb>(parsed);
	REQUIRE(emb.Entries().size() == 2);
	CHECK(emb.Entries()[1].name.empty());
	CHECK(emb.Data(emb.Entries()[1]).size() == 3);
}

TEST_CASE("an #EMZ expands to its content; other bytes pass as they are")
{
	const Bytes content = Sample();
	auto expanded = Expand(PackEmz(content));
	REQUIRE(std::holds_alternative<Bytes>(expanded));
	CHECK(std::get<Bytes>(expanded) == content);
	auto text = Expand(Text("#BL,RYU\r\n"));
	REQUIRE(std::holds_alternative<Bytes>(text));
	CHECK(std::get<Bytes>(text) == Text("#BL,RYU\r\n"));
}

TEST_CASE("a damaged #EMZ is corrupt")
{
	const Bytes good = PackEmz(Sample());
	const auto corrupt = [](Bytes bytes) {
		auto result = Expand(std::move(bytes));
		return std::holds_alternative<ArchiveError>(result) && std::get<ArchiveError>(result) == ArchiveError::Corrupt;
	};
	Bytes longer = good;
	PutWord(longer, 8, static_cast<std::uint32_t>(Sample().size() + 1));
	CHECK(corrupt(longer));
	Bytes shorter = good;
	PutWord(shorter, 8, static_cast<std::uint32_t>(Sample().size() - 1));
	CHECK(corrupt(shorter));
	Bytes huge = good;
	PutWord(huge, 8, static_cast<std::uint32_t>(kMaxExpandedBytes + 1));
	CHECK(corrupt(huge));
	Bytes zero = good;
	PutWord(zero, 8, 0);
	CHECK(corrupt(zero));
	for (const std::uint32_t start : {0u, 15u, static_cast<std::uint32_t>(good.size()), 0xFFFFFFFFu}) {
		Bytes moved = good;
		PutWord(moved, 12, start);
		CHECK(corrupt(moved));
	}
	Bytes garbage = good;
	for (std::size_t i = 16; i < garbage.size(); ++i) garbage[i] = 0xFF;
	CHECK(corrupt(garbage));
	CHECK(corrupt(Text("#EMZ")));
	Bytes cut = good;
	cut.resize(good.size() / 2);
	CHECK(corrupt(cut));
}

TEST_CASE("hostile #EMB headers are refused")
{
	const Bytes good = Sample();
	const auto with = [&](std::size_t at, std::uint32_t value) {
		Bytes bytes = good;
		PutWord(bytes, at, value);
		return Emb::Parse(std::move(bytes));
	};
	CHECK(ErrorOf(with(12, static_cast<std::uint32_t>(kMaxEntries + 1))) == ArchiveError::Corrupt);
	CHECK(ErrorOf(with(12, 0xFFFFFFFFu)) == ArchiveError::Corrupt);
	CHECK(ErrorOf(with(24, static_cast<std::uint32_t>(good.size()))) == ArchiveError::Corrupt);
	CHECK(ErrorOf(with(24, 8)) == ArchiveError::Corrupt);
	CHECK(ErrorOf(with(28, static_cast<std::uint32_t>(good.size() - 2))) == ArchiveError::Corrupt);
	CHECK(ErrorOf(with(28, 4)) == ArchiveError::Corrupt);
	// The first entry's offset and size: wrapping, past the end.
	CHECK(ErrorOf(with(32, 0xFFFFFFF0u)) == ArchiveError::Corrupt);
	CHECK(ErrorOf(with(36, static_cast<std::uint32_t>(good.size()))) == ArchiveError::Corrupt);
	CHECK(ErrorOf(with(36, 0xFFFFFFFFu)) == ArchiveError::Corrupt);
	// A name's offset outside the archive, and a name that never ends.
	const std::size_t names = 32 + 3 * 8;
	CHECK(ErrorOf(with(names, 0xFFFFFFFFu)) == ArchiveError::Corrupt);
	Bytes endless = PackEmb({{std::string(300, 'a'), Text("x")}});
	CHECK(ErrorOf(Emb::Parse(endless)) == ArchiveError::Corrupt);
	// One empty entry at the very end: the name at 44 is followed by padding to 64; letters over its NUL and the
	// padding leave a name that runs to the end of the archive.
	Bytes unterminated = PackEmb({{"name", {}}});
	REQUIRE(unterminated.size() == 64);
	CHECK(std::holds_alternative<Emb>(Emb::Parse(unterminated)));
	for (std::size_t i = 44; i < unterminated.size(); ++i) unterminated[i] = 'a';
	CHECK(ErrorOf(Emb::Parse(unterminated)) == ArchiveError::Corrupt);

	CHECK(ErrorOf(Emb::Parse(Text("#BL,#BL"))) == ArchiveError::NotAnArchive);
	CHECK(ErrorOf(Emb::Parse(Text("#EMB"))) == ArchiveError::Corrupt);
	CHECK(ErrorOf(Emb::Parse({})) == ArchiveError::NotAnArchive);
}

TEST_CASE("every cut and many flipped bytes of an archive parse inside it or are refused")
{
	const Bytes good = Sample();
	for (std::size_t size = 0; size < good.size(); ++size) {
		auto parsed = Emb::Parse(Bytes(good.begin(), good.begin() + static_cast<std::ptrdiff_t>(size)));
		if (const auto* emb = std::get_if<Emb>(&parsed)) CHECK(InsideEveryEntry(*emb));
	}
	int parsedCount = 0;
	for (std::size_t at = 0; at < good.size(); ++at)
		for (const std::uint8_t value : {std::uint8_t{0x00}, std::uint8_t{0x7F}, std::uint8_t{0x80}, std::uint8_t{0xFF}}) {
			Bytes bytes = good;
			bytes[at] = value;
			auto parsed = Emb::Parse(std::move(bytes));
			if (const auto* emb = std::get_if<Emb>(&parsed)) {
				++parsedCount;
				CHECK(InsideEveryEntry(*emb));
			}
		}
	// Most single-byte changes are in the entries' data and still parse.
	CHECK(parsedCount > 0);
}

TEST_CASE("DDS headers: size and format")
{
	const auto header = [](const Bytes& bytes) { return ReadDdsHeader(bytes); };
	REQUIRE(header(MakeDds(128, 64, "DXT1")));
	CHECK(header(MakeDds(128, 64, "DXT1"))->width == 128);
	CHECK(header(MakeDds(128, 64, "DXT1"))->height == 64);
	CHECK(header(MakeDds(4, 4, "DXT1"))->format == PixelFormat::Dxt1);
	CHECK(header(MakeDds(4, 4, "DXT3"))->format == PixelFormat::Dxt3);
	CHECK(header(MakeDds(4, 4, "DXT5"))->format == PixelFormat::Dxt5);
	CHECK(header(MakeDds(4, 4))->format == PixelFormat::Bgra32);
	CHECK(header(MakeDds(4, 4, "ATI2"))->format == PixelFormat::Other);
	Bytes cut = MakeDds(4, 4);
	cut.resize(127);
	CHECK_FALSE(header(cut));
	Bytes zero = MakeDds(4, 4);
	PutWord(zero, 16, 0);
	CHECK_FALSE(header(zero));
	Bytes huge = MakeDds(4, 4);
	PutWord(huge, 12, 16385);
	CHECK_FALSE(header(huge));
	Bytes notDds = MakeDds(4, 4);
	notDds[0] = 'X';
	CHECK_FALSE(header(notDds));
}

TEST_CASE("a game file is read whole and bounded, an #EMZ expanded")
{
	GameFolder game;
	const auto read = [](const std::filesystem::path& path) { return ReadGameFile(path); };
	const auto errorOf = [](const Result<Bytes>& result) {
		REQUIRE(std::holds_alternative<ArchiveError>(result));
		return std::get<ArchiveError>(result);
	};
	CHECK(errorOf(read(game.Root() / "nothing.emz")) == ArchiveError::Missing);
	CHECK(errorOf(read(game.Root())) == ArchiveError::Unreadable);
	const auto large = game.Write("resource", "large.emz", Text("#EMB"));
	std::filesystem::resize_file(large, kMaxFileBytes + 1);
	CHECK(errorOf(read(large)) == ArchiveError::TooLarge);

	const auto packed = game.Write("resource", "packed.emz", PackEmz(Sample()));
	auto expanded = read(packed);
	REQUIRE(std::holds_alternative<Bytes>(expanded));
	CHECK(std::get<Bytes>(expanded) == Sample());
	auto emb = ReadEmb(packed);
	REQUIRE(std::holds_alternative<Emb>(emb));
	CHECK(std::get<Emb>(emb).Entries().size() == 3);
	CHECK(ErrorOf(ReadEmb(game.Write("resource", "layout.emz", Text("#BL,RYU\r\n")))) == ArchiveError::NotAnArchive);
}
