// The game's select grids (src/ember/SfxtSelectLayout): the text as the game writes it (CR LF, a closing NUL line,
// blank cells), what refuses a layout, and the board made from one: the occupied box at the origin, Random's cell,
// unknown and repeated codes left out, and the catalog's ids the layout lacks on rows of their own. The layouts here
// are made up for the tests, in the game's format.
#include <doctest/doctest.h>

#include "ArtFixtures.hxx"
#include "ember/SfxtSelectLayout.hxx"

#include <string>
#include <vector>

using namespace sfxte::art;
using namespace art_fixtures;
using namespace std::string_view_literals;

namespace {

SelectLayout Parsed(std::string_view text)
{
	auto parsed = ParseSelectLayout(Text(text));
	REQUIRE(std::holds_alternative<SelectLayout>(parsed));
	return std::get<SelectLayout>(parsed);
}

LayoutError Refused(std::string_view text)
{
	auto parsed = ParseSelectLayout(Text(text));
	REQUIRE(std::holds_alternative<LayoutError>(parsed));
	return std::get<LayoutError>(parsed);
}

// A small catalog: AAA is 0, BBB 1, CCC 2, DDD 3.
int IdOf(std::string_view token)
{
	static const std::vector<std::string> codes = {"AAA", "BBB", "CCC", "DDD"};
	for (std::size_t i = 0; i < codes.size(); ++i)
		if (codes[i] == token) return static_cast<int>(i);
	return -1;
}

int IdAt(const Board& board, int row, int column)
{
	for (const BoardCell& cell : board.cells)
		if (cell.row == row && cell.column == column) return cell.id;
	return -2;
}

} // namespace

TEST_CASE("a layout as the game writes it")
{
	const SelectLayout layout = Parsed("#BL,#BL,#BL,#BL\r\n#BL,AAA,#RN,#BL\r\n#BL,BBB,CCC\r\n\0\r\n"sv);
	CHECK(layout.rows == 3);
	CHECK(layout.columns == 4);
	REQUIRE(layout.cells.size() == 4);
	CHECK(layout.cells[0].row == 1);
	CHECK(layout.cells[0].column == 1);
	CHECK(layout.cells[0].token == "AAA");
	CHECK(layout.cells[1].token == "#RN");
	CHECK(layout.cells[3].row == 2);
	CHECK(layout.cells[3].column == 2);
	CHECK(layout.cells[3].token == "CCC");
	// Spaces around tokens and bare LF endings are taken as well; empty lines are not rows.
	const SelectLayout loose = Parsed("\n AAA , BBB \n\nCCC\n");
	CHECK(loose.rows == 2);
	CHECK(loose.columns == 2);
	CHECK(loose.cells[2].token == "CCC");
	CHECK(loose.cells[2].row == 1);
}

TEST_CASE("what refuses a layout")
{
	CHECK(Refused("") == LayoutError::Empty);
	CHECK(Refused("\0\r\n"sv) == LayoutError::Empty);
	CHECK(Refused("AAA,,BBB") == LayoutError::BadToken);
	CHECK(Refused("AAA,") == LayoutError::BadToken);
	CHECK(Refused("A-A") == LayoutError::BadToken);
	CHECK(Refused("ABCDEFGHI") == LayoutError::BadToken);
	CHECK(Refused("AA\0A"sv) == LayoutError::BadToken);
	std::string wide = "AAA";
	for (int i = 1; i <= kMaxLayoutSide; ++i) wide += ",#BL";
	CHECK(Refused(wide) == LayoutError::TooLarge);
	std::string tall;
	for (int i = 0; i <= kMaxLayoutSide; ++i) tall += "#BL\r\n";
	CHECK(Refused(tall) == LayoutError::TooLarge);
	CHECK(Refused(std::string(kMaxLayoutBytes + 1, '\n')) == LayoutError::TooLarge);
	// The largest grid is accepted.
	std::string full;
	for (int row = 0; row < kMaxLayoutSide; ++row) {
		for (int column = 0; column < kMaxLayoutSide; ++column) full += column ? ",#BL" : "#BL";
		full += "\n";
	}
	CHECK(full.size() <= kMaxLayoutBytes);
	CHECK(Parsed(full).columns == kMaxLayoutSide);
}

TEST_CASE("a board from a layout: the occupied box, Random, and what it leaves out")
{
	const SelectLayout layout = Parsed("#BL,#BL,#BL,#BL\r\n#BL,#RN,AAA,#BL\r\n#BL,ZZZ,BBB,AAA\r\n#BL,#RN,#BL,#BL\r\n");
	const Board board = PlaceOnBoard(layout, 4, IdOf, kRandomFighterToken);
	// Rows 1-2 and columns 1-2 hold what is placed (ZZZ is unknown; the second AAA and #RN are repeats); the
	// catalog's CCC and DDD are on a row of their own under them.
	CHECK(board.columns == 2);
	CHECK(board.rows == 3);
	CHECK(IdAt(board, 0, 0) == kRandomCell);
	CHECK(IdAt(board, 0, 1) == 0);
	CHECK(IdAt(board, 1, 1) == 1);
	CHECK(IdAt(board, 1, 0) == -2);
	CHECK(IdAt(board, 2, 0) == 2);
	CHECK(IdAt(board, 2, 1) == 3);
	CHECK(board.skipped == std::vector<std::string>{"ZZZ", "AAA", "#RN"});
	CHECK(board.cells.size() == 5);
}

TEST_CASE("ids no layout places wrap at the board's width, eight across without a layout")
{
	const Board narrow = PlaceOnBoard(Parsed("AAA,BBB"), 4, IdOf, kRandomFighterToken);
	CHECK(narrow.columns == 2);
	CHECK(narrow.rows == 2);
	CHECK(IdAt(narrow, 1, 0) == 2);
	CHECK(IdAt(narrow, 1, 1) == 3);

	const Board none = PlaceOnBoard(Parsed("#BL,ZZZ"), 10, [](std::string_view) { return -1; }, kRandomFighterToken);
	CHECK(none.columns == 8);
	CHECK(none.rows == 2);
	CHECK(IdAt(none, 0, 7) == 7);
	CHECK(IdAt(none, 1, 1) == 9);
	CHECK(none.skipped == std::vector<std::string>{"ZZZ"});

	// Stages: Random is RND, and #RN is only a token the catalog does not know.
	const Board stages = PlaceOnBoard(Parsed("RND,AAA\r\n#RN,BBB"), 2, IdOf, kRandomStageToken);
	CHECK(IdAt(stages, 0, 0) == kRandomCell);
	CHECK(stages.skipped == std::vector<std::string>{"#RN"});
}
