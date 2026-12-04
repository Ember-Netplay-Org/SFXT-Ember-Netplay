#pragma once

// Synthetic game data for the picker's art tests: #EMB packs, #EMZ wrappers, DDS headers and game folders, all built
// here, so not one byte of the game is in the repository. The layouts are the ones src/ember/SfxtArchive.hxx
// describes.

#include "ember/SfxtArchive.hxx"

#include <zlib.h>

#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

namespace art_fixtures {

using sfxte::art::Bytes;

inline void PutWord(Bytes& bytes, std::size_t at, std::uint32_t value)
{
	for (int i = 0; i < 4; ++i) bytes[at + i] = static_cast<std::uint8_t>(value >> (8 * i));
}

inline Bytes Text(std::string_view text)
{
	return Bytes(text.begin(), text.end());
}

struct Entry {
	std::string name;
	Bytes data;
};

// An #EMB as the game writes one: header, table, names table, names, then each entry's data on a 16-byte boundary.
inline Bytes PackEmb(const std::vector<Entry>& entries, bool withNames = true)
{
	const auto count = static_cast<std::uint32_t>(entries.size());
	Bytes bytes(32 + entries.size() * 8, 0);
	std::memcpy(bytes.data(), "#EMB\xFE\xFF\x20\x00\x01\x00\x01\x00", 12);
	PutWord(bytes, 12, count);
	PutWord(bytes, 24, 32);
	if (withNames) {
		const std::size_t names = bytes.size();
		PutWord(bytes, 28, static_cast<std::uint32_t>(names));
		bytes.resize(names + entries.size() * 4);
		for (std::size_t i = 0; i < entries.size(); ++i) {
			PutWord(bytes, names + i * 4, static_cast<std::uint32_t>(bytes.size()));
			bytes.insert(bytes.end(), entries[i].name.begin(), entries[i].name.end());
			bytes.push_back(0);
		}
	}
	for (std::size_t i = 0; i < entries.size(); ++i) {
		bytes.resize((bytes.size() + 15) / 16 * 16);
		const std::size_t row = 32 + i * 8;
		PutWord(bytes, row, static_cast<std::uint32_t>(bytes.size() - row));
		PutWord(bytes, row + 4, static_cast<std::uint32_t>(entries[i].data.size()));
		bytes.insert(bytes.end(), entries[i].data.begin(), entries[i].data.end());
	}
	return bytes;
}

// One DXT1 block: two 565 colours and every pixel's index `index` (index 3 is transparent black where c0 <= c1).
inline Bytes Dxt1Block(std::uint16_t c0, std::uint16_t c1, int index)
{
	std::uint32_t indices = 0;
	for (int i = 0; i < 16; ++i) indices |= static_cast<std::uint32_t>(index) << (2 * i);
	Bytes block{static_cast<std::uint8_t>(c0), static_cast<std::uint8_t>(c0 >> 8), static_cast<std::uint8_t>(c1),
		static_cast<std::uint8_t>(c1 >> 8), 0, 0, 0, 0};
	PutWord(block, 4, indices);
	return block;
}

// An #EMZ of `content`: the 16-byte header and a raw deflate stream.
inline Bytes PackEmz(const Bytes& content)
{
	z_stream stream{};
	deflateInit2(&stream, Z_BEST_SPEED, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY);
	Bytes body(deflateBound(&stream, static_cast<uLong>(content.size())));
	stream.next_in = const_cast<Bytef*>(content.data());
	stream.avail_in = static_cast<uInt>(content.size());
	stream.next_out = body.data();
	stream.avail_out = static_cast<uInt>(body.size());
	deflate(&stream, Z_FINISH);
	body.resize(stream.total_out);
	deflateEnd(&stream);
	Bytes bytes(16, 0);
	std::memcpy(bytes.data(), "#EMZ", 4);
	PutWord(bytes, 8, static_cast<std::uint32_t>(content.size()));
	PutWord(bytes, 12, 16);
	bytes.insert(bytes.end(), body.begin(), body.end());
	return bytes;
}

// A DDS of `width` x `height`: `fourCc` ("DXT1", "DXT5") or, with none, 32-bit BGRA; the pixels a pattern.
inline Bytes MakeDds(int width, int height, const char* fourCc = nullptr)
{
	Bytes bytes(128, 0);
	std::memcpy(bytes.data(), "DDS ", 4);
	PutWord(bytes, 4, 124);
	PutWord(bytes, 12, static_cast<std::uint32_t>(height));
	PutWord(bytes, 16, static_cast<std::uint32_t>(width));
	if (fourCc) {
		PutWord(bytes, 80, 0x4);
		std::memcpy(bytes.data() + 84, fourCc, 4);
	} else {
		PutWord(bytes, 80, 0x41);
		PutWord(bytes, 88, 32);
		PutWord(bytes, 92, 0xFF0000);
		PutWord(bytes, 96, 0xFF00);
		PutWord(bytes, 100, 0xFF);
		PutWord(bytes, 104, 0xFF000000u);
	}
	for (int i = 0; i < width * height; ++i) bytes.push_back(static_cast<std::uint8_t>(i));
	return bytes;
}

// A game folder in the temporary folder, removed with the object.
class GameFolder {
public:
	GameFolder()
		: root_(std::filesystem::temp_directory_path() /
			  ("sfxt-picker-art-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())))
	{
		std::filesystem::create_directories(root_);
	}
	~GameFolder()
	{
		std::error_code error;
		std::filesystem::remove_all(root_, error);
	}
	GameFolder(const GameFolder&) = delete;
	GameFolder& operator=(const GameFolder&) = delete;

	const std::filesystem::path& Root() const { return root_; }
	// Writes `bytes` at `layer`/`relative` ("resource", "CMN/...").
	std::filesystem::path Write(const char* layer, std::string_view relative, const Bytes& bytes) const
	{
		const auto path = root_ / layer / std::filesystem::path(std::string(relative));
		std::filesystem::create_directories(path.parent_path());
		std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()),
			static_cast<std::streamsize>(bytes.size()));
		return path;
	}

private:
	std::filesystem::path root_;
};

} // namespace art_fixtures
