#pragma once

// The game's own select-screen grids, so Ember's board puts every fighter where the game's select screen does (as
// SFV Ember's board follows SFV's). The game keeps them as text in selector_layout.emz (chara_select's is plain text
// under that name; stage_select's is an #EMZ of text, SfxtArchive::Expand): one line per row of comma-separated
// tokens, a three-letter code for a fighter or stage, "#BL" for an empty cell, "#RN" (fighters) or "RND" (stages)
// for Random. Lines end in CR LF; the stage file ends with a line holding a NUL.
//
// Parsing is bounded (kMaxLayoutBytes, kMaxLayoutSide) and strict about tokens: a token of anything but letters,
// digits and '#', or longer than kMaxTokenBytes, refuses the whole layout, so a damaged file falls back to Ember's
// own order rather than to half a grid. No exceptions leave this module.

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace sfxte::art {

constexpr std::size_t kMaxLayoutBytes = 4096;
constexpr int kMaxLayoutSide = 32;
constexpr std::size_t kMaxTokenBytes = 8;
constexpr std::string_view kBlankToken = "#BL";
constexpr std::string_view kRandomFighterToken = "#RN";
constexpr std::string_view kRandomStageToken = "RND";

struct LayoutCell {
	int row = 0;
	int column = 0;
	std::string token;
};

// The grid's size and its cells that are not blank, row by row.
struct SelectLayout {
	int rows = 0;
	int columns = 0;
	std::vector<LayoutCell> cells;
};

enum class LayoutError { Empty, TooLarge, BadToken };
const char* Describe(LayoutError error);

std::variant<SelectLayout, LayoutError> ParseSelectLayout(std::span<const std::uint8_t> text);

// A board cell: an id from the caller's catalog, or kRandomCell.
constexpr int kRandomCell = -1;
struct BoardCell {
	int row = 0;
	int column = 0;
	int id = kRandomCell;
};

// The layout as a board of `count` ids: the box of its cells moved to row 0, column 0; Random's cell where it has one;
// every id it does not place on rows of their own under it, in id order, as many across as the board is wide (eight,
// SF4 Ember's board, when the layout places none); the
// tokens it names that `idOf` does not know (-1), and repeats of a placed one, left out and listed in `skipped`.
struct Board {
	int rows = 0;
	int columns = 0;
	std::vector<BoardCell> cells;
	std::vector<std::string> skipped;
};
Board PlaceOnBoard(const SelectLayout& layout, int count, const std::function<int(std::string_view token)>& idOf,
	std::string_view randomToken);

// The board the game's layout file `layoutFile` (relative to a layer, SfxtArtFiles) places for `codes`, the game's codes
// in id order. A file that is missing or does not parse gives the board of no layout, and the problem says why.
struct ReadBoardResult {
	Board board;
	std::optional<std::string> problem;
};
ReadBoardResult ReadBoard(const std::filesystem::path& gameRoot, std::string_view layoutFile, const std::vector<std::string>& codes,
	std::string_view randomToken);

} // namespace sfxte::art
