#include "ember/SfxtSelectLayout.hxx"

#include "ember/SfxtArchive.hxx"
#include "ember/SfxtArtFiles.hxx"

#include <algorithm>

namespace sfxte::art {

namespace {

// Ember's own width for ids that no layout places (SF4 Ember's board is eight across).
constexpr int kFallbackColumns = 8;

std::string_view Trimmed(std::string_view text)
{
	constexpr std::string_view kSpace(" \t\r\0", 4);
	const std::size_t first = text.find_first_not_of(kSpace);
	if (first == std::string_view::npos) return {};
	return text.substr(first, text.find_last_not_of(kSpace) - first + 1);
}

bool PlainToken(std::string_view token)
{
	return !token.empty() && token.size() <= kMaxTokenBytes && std::all_of(token.begin(), token.end(), [](char c) {
		return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '#';
	});
}

} // namespace

const char* Describe(LayoutError error)
{
	switch (error) {
	case LayoutError::Empty: return "empty";
	case LayoutError::TooLarge: return "too large";
	case LayoutError::BadToken: return "bad token";
	}
	return "unknown";
}

std::variant<SelectLayout, LayoutError> ParseSelectLayout(std::span<const std::uint8_t> text)
{
	if (text.size() > kMaxLayoutBytes) return LayoutError::TooLarge;
	const std::string_view all(reinterpret_cast<const char*>(text.data()), text.size());
	SelectLayout layout;
	for (std::size_t start = 0; start < all.size();) {
		const std::size_t end = std::min(all.find('\n', start), all.size());
		const std::string_view line = Trimmed(all.substr(start, end - start));
		start = end + 1;
		if (line.empty()) continue;
		if (layout.rows == kMaxLayoutSide) return LayoutError::TooLarge;
		int column = 0;
		for (std::size_t from = 0; from <= line.size(); ++column) {
			const std::size_t comma = std::min(line.find(',', from), line.size());
			const std::string_view token = Trimmed(line.substr(from, comma - from));
			from = comma + 1;
			if (column == kMaxLayoutSide) return LayoutError::TooLarge;
			if (!PlainToken(token)) return LayoutError::BadToken;
			if (token != kBlankToken) layout.cells.push_back({layout.rows, column, std::string(token)});
		}
		layout.columns = std::max(layout.columns, column);
		++layout.rows;
	}
	if (layout.rows == 0) return LayoutError::Empty;
	return layout;
}

Board PlaceOnBoard(const SelectLayout& layout, int count, const std::function<int(std::string_view token)>& idOf,
	std::string_view randomToken)
{
	Board board;
	std::vector<bool> placed(static_cast<std::size_t>(std::max(count, 0)), false);
	bool randomPlaced = false;
	int top = kMaxLayoutSide, left = kMaxLayoutSide, bottom = -1, right = -1;
	for (const LayoutCell& cell : layout.cells) {
		// Random is its token, never an id: a catalog's "unknown" (-1) must not read as Random.
		const bool random = cell.token == randomToken;
		const int id = random ? kRandomCell : idOf(cell.token);
		const bool known = random || (id >= 0 && id < count);
		const bool repeat = random ? randomPlaced : known && placed[static_cast<std::size_t>(id)];
		if (!known || repeat) {
			board.skipped.push_back(cell.token);
			continue;
		}
		if (random) randomPlaced = true;
		else placed[static_cast<std::size_t>(id)] = true;
		board.cells.push_back({cell.row, cell.column, id});
		top = std::min(top, cell.row);
		left = std::min(left, cell.column);
		bottom = std::max(bottom, cell.row);
		right = std::max(right, cell.column);
	}
	if (board.cells.empty()) {
		board.columns = kFallbackColumns;
	} else {
		board.rows = bottom - top + 1;
		board.columns = right - left + 1;
		for (BoardCell& cell : board.cells) {
			cell.row -= top;
			cell.column -= left;
		}
	}
	int added = 0;
	for (int id = 0; id < count; ++id) {
		if (placed[static_cast<std::size_t>(id)]) continue;
		board.cells.push_back({board.rows + added / board.columns, added % board.columns, id});
		++added;
	}
	board.rows += (added + board.columns - 1) / board.columns;
	return board;
}

ReadBoardResult ReadBoard(const std::filesystem::path& gameRoot, std::string_view layoutFile, const std::vector<std::string>& codes,
	std::string_view randomToken)
{
	const auto idOf = [&codes](std::string_view token) {
		const auto found = std::find(codes.begin(), codes.end(), token);
		return found == codes.end() ? -1 : static_cast<int>(found - codes.begin());
	};
	const int count = static_cast<int>(codes.size());
	const auto fallback = [&](const char* why) {
		return ReadBoardResult{PlaceOnBoard({}, count, idOf, randomToken), std::string(layoutFile) + ": " + why};
	};
	const std::optional<GameFile> file = Locate(gameRoot, layoutFile);
	Result<Bytes> text = file ? ReadGameFile(file->path) : Result<Bytes>(ArchiveError::Missing);
	if (const auto* error = std::get_if<ArchiveError>(&text)) return fallback(Describe(*error));
	const auto layout = ParseSelectLayout(std::get<Bytes>(text));
	if (const auto* error = std::get_if<LayoutError>(&layout)) return fallback(Describe(*error));
	return {PlaceOnBoard(std::get<SelectLayout>(layout), count, idOf, randomToken), std::nullopt};
}

} // namespace sfxte::art
