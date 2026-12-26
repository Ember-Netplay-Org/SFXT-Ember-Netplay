#include "ember/SfxtRosterLua.hxx"

#include <charconv>
#include <deque>
#include <optional>
#include <set>

namespace sfxte::roster {

namespace {

enum class Kind { End, String, Number, Name, Symbol };

struct Token {
	Kind kind = Kind::End;
	std::string text; // a string's characters, a number as written, a name, a symbol's one character
	int line = 0;
	bool Is(char symbol) const { return kind == Kind::Symbol && text[0] == symbol; }
	bool IsName(std::string_view name) const { return kind == Kind::Name && text == name; }
};

bool Digit(char c) { return c >= '0' && c <= '9'; }
bool NameStart(char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_'; }

// A piece of the file as an error shows it: its first characters, the ones a log line cannot hold as `?`.
std::string Shown(std::string_view text)
{
	constexpr std::size_t kShown = 20;
	std::string shown(text.substr(0, kShown));
	for (char& c : shown)
		if (c < 0x20 || c >= 0x7F) c = '?';
	return text.size() > kShown ? shown + "..." : shown;
}

std::string At(int line, const std::string& what)
{
	return "line " + std::to_string(line) + ": " + what;
}

// const.lua's text as tokens, without spaces and comments.
class Lexer {
public:
	explicit Lexer(std::string_view text) : text_(text) {}

	// The next token (End at the end of the text); false and `error` at text that is none.
	bool Next(Token& token, std::string& error)
	{
		SkipSpace();
		token = {Kind::End, {}, line_};
		if (at_ >= text_.size()) return true;
		const char c = text_[at_];
		if (c == '\'' || c == '"') return String(token, error);
		if (Digit(c) || (c == '.' && Digit(Char(1)))) return Number(token);
		if (NameStart(c)) {
			std::size_t end = at_ + 1;
			while (end < text_.size() && (NameStart(text_[end]) || Digit(text_[end]))) ++end;
			return Took(token, Kind::Name, end);
		}
		if (std::string_view("{}[]=,;-").find(c) != std::string_view::npos) return Took(token, Kind::Symbol, at_ + 1);
		error = At(line_, "cannot read '" + Shown(text_.substr(at_)) + "'");
		return false;
	}

private:
	char Char(std::size_t ahead) const { return at_ + ahead < text_.size() ? text_[at_ + ahead] : '\0'; }

	bool Took(Token& token, Kind kind, std::size_t end)
	{
		token.kind = kind;
		token.text.assign(text_.substr(at_, end - at_));
		at_ = end;
		return true;
	}

	void SkipSpace()
	{
		while (at_ < text_.size()) {
			const char c = text_[at_];
			if (c == '\n') ++line_;
			if (c == ' ' || c == '\t' || c == '\r' || c == '\n') ++at_;
			else if (c == '-' && Char(1) == '-') SkipComment();
			else return;
		}
	}

	// `--[[ ... ]]` (with any number of = between the brackets) or `--` to the line's end.
	void SkipComment()
	{
		at_ += 2;
		std::size_t open = at_;
		if (Char(0) == '[') {
			++open;
			while (open < text_.size() && text_[open] == '=') ++open;
			if (open < text_.size() && text_[open] == '[') {
				const std::string close = "]" + std::string(open - at_ - 1, '=') + "]";
				if (const std::size_t end = text_.find(close, open + 1); end != std::string_view::npos) {
					for (std::size_t i = at_; i < end; ++i) line_ += text_[i] == '\n';
					at_ = end + close.size();
					return;
				}
			}
		}
		while (at_ < text_.size() && text_[at_] != '\n') ++at_;
	}

	// A quoted string on one line; a backslash takes the next character as it is.
	bool String(Token& token, std::string& error)
	{
		const char quote = text_[at_];
		std::size_t end = at_ + 1;
		std::string value;
		int lines = 0;
		for (; end < text_.size() && text_[end] != quote && text_[end] != '\n'; ++end) {
			if (text_[end] == '\\' && ++end == text_.size()) break;
			lines += text_[end] == '\n';
			value += text_[end];
		}
		if (end >= text_.size() || text_[end] != quote) {
			error = At(line_, "a string is not closed");
			return false;
		}
		token.kind = Kind::String;
		token.text = std::move(value);
		line_ += lines;
		at_ = end + 1;
		return true;
	}

	// 12, 12.5, 1e3, .5
	bool Number(Token& token)
	{
		std::size_t end = at_;
		while (end < text_.size() && Digit(text_[end])) ++end;
		if (end < text_.size() && text_[end] == '.') {
			++end;
			while (end < text_.size() && Digit(text_[end])) ++end;
		}
		if (end < text_.size() && (text_[end] == 'e' || text_[end] == 'E')) {
			std::size_t exponent = end + 1;
			if (exponent < text_.size() && (text_[exponent] == '-' || text_[exponent] == '+')) ++exponent;
			if (exponent < text_.size() && Digit(text_[exponent])) {
				while (exponent < text_.size() && Digit(text_[exponent])) ++exponent;
				end = exponent;
			}
		}
		return Took(token, Kind::Number, end);
	}

	std::string_view text_;
	std::size_t at_ = 0;
	int line_ = 1;
};

// A value read: what the roster needs of it.
struct Value {
	enum class Type { String, Whole, Other } type = Type::Other;
	std::string text; // a string's characters
	int whole = 0;
};

// Tables deeper than this are no const.lua.
constexpr int kMaxDepth = 32;
// More entries than this are no roster (Adopt takes far fewer).
constexpr std::size_t kMaxListed = 1024;

class Reader {
public:
	explicit Reader(std::string_view text) : lexer_(text) {}

	const std::string& Error() const { return error_; }

	// Reads up to and over the top-level `name = {`.
	bool FindTable(std::string_view name)
	{
		int depth = 0;
		for (Token token; Take(token);) {
			if (token.kind == Kind::End) return Fail("no `" + std::string(name) + " = {` table");
			if (token.Is('{')) ++depth;
			else if (token.Is('}') && depth > 0) --depth;
			else if (depth == 0 && token.IsName(name)) {
				const Token* equals = Peek(0);
				const Token* brace = Peek(1);
				if (!equals || !brace) return false;
				if (equals->Is('=') && brace->Is('{')) return Take(token) && Take(token);
			}
		}
		return false;
	}

	// The fighters of a `charas` table whose `{` was read: each entry a table with a key for every value.
	bool Fighters(std::vector<ListedFighter>& fighters)
	{
		for (;;) {
			const Token* next = Peek(0);
			if (!next) return false;
			if (next->Is('}')) break;
			if (next->kind == Kind::End) return Fail(At(next->line, "a table is not closed"));
			const std::string where = "charas[" + std::to_string(fighters.size()) + "]";
			if (!next->Is('{')) return Fail(At(next->line, where + " is not a fighter's table"));
			if (fighters.size() == kMaxListed) return Fail(At(next->line, "charas lists more than " + std::to_string(kMaxListed) + " fighters"));
			Token brace;
			ListedFighter fighter;
			if (!Take(brace) || !FighterEntry(where, fighter) || !Separator()) return false;
			fighters.push_back(std::move(fighter));
		}
		if (fighters.empty()) return Fail("charas is not a list of fighters");
		return true;
	}

private:
	bool Fail(std::string error)
	{
		error_ = std::move(error);
		return false;
	}

	// The token `ahead` places on, or null (Error says why).
	const Token* Peek(std::size_t ahead)
	{
		while (ahead_.size() <= ahead) {
			Token token;
			if (!lexer_.Next(token, error_)) return nullptr;
			ahead_.push_back(std::move(token));
		}
		return &ahead_[ahead];
	}

	bool Take(Token& token)
	{
		if (!Peek(0)) return false;
		token = std::move(ahead_.front());
		ahead_.pop_front();
		return true;
	}

	bool Expect(char symbol)
	{
		Token token;
		if (!Take(token)) return false;
		if (token.Is(symbol)) return true;
		return Fail(At(token.line, std::string("expected ") + symbol + ", found '" + Shown(token.text) + "'"));
	}

	// After an entry: `,` or `;`, or the table's `}` next.
	bool Separator()
	{
		const Token* next = Peek(0);
		if (!next) return false;
		if (next->Is(',') || next->Is(';')) {
			Token separator;
			return Take(separator);
		}
		if (next->Is('}')) return true;
		if (next->kind == Kind::End) return Fail(At(next->line, "a table is not closed"));
		return Fail(At(next->line, "expected , or }, found '" + Shown(next->text) + "'"));
	}

	// An entry's key, `['key'] =`, `[1] =` or `key =`; none for a bare value.
	bool Key(std::optional<std::string>& key)
	{
		key.reset();
		const Token* next = Peek(0);
		const Token* after = Peek(1);
		if (!next || !after) return false;
		Token token;
		if (next->Is('[')) {
			if (!Take(token) || !Take(token)) return false;
			if (token.kind != Kind::String && token.kind != Kind::Number) return Fail(At(token.line, "cannot read a key at '" + Shown(token.text) + "'"));
			key = std::move(token.text);
			return Expect(']') && Expect('=');
		}
		if (next->kind == Kind::Name && after->Is('=')) {
			if (!Take(token)) return false;
			key = std::move(token.text);
			return Take(token);
		}
		return true;
	}

	// A string, a number (with its sign), true, false, nil or a table (read over).
	bool ReadValue(Value& value, int depth)
	{
		value = {};
		Token token;
		if (!Take(token)) return false;
		bool negative = false;
		if (token.Is('-')) {
			negative = true;
			const int line = token.line;
			if (!Take(token)) return false;
			if (token.kind != Kind::Number) return Fail(At(line, "expected a number, found '" + Shown(token.text) + "'"));
		}
		switch (token.kind) {
		case Kind::String:
			value.type = Value::Type::String;
			value.text = std::move(token.text);
			return true;
		case Kind::Number: {
			const char* end = token.text.data() + token.text.size();
			int whole = 0;
			if (const auto read = std::from_chars(token.text.data(), end, whole); read.ec == std::errc() && read.ptr == end) {
				value.type = Value::Type::Whole;
				value.whole = negative ? -whole : whole;
			}
			return true;
		}
		case Kind::Name:
			if (token.text == "true" || token.text == "false" || token.text == "nil") return true;
			break;
		case Kind::Symbol:
			if (token.Is('{')) return Table(depth + 1);
			break;
		case Kind::End: return Fail(At(token.line, "a table is not closed"));
		}
		return Fail(At(token.line, "cannot read a value at '" + Shown(token.text) + "'"));
	}

	// The rest of a table whose `{` was read, read over.
	bool Table(int depth)
	{
		if (depth > kMaxDepth) return Fail("tables nested too deep");
		for (;;) {
			const Token* next = Peek(0);
			if (!next) return false;
			if (next->Is('}')) break;
			std::optional<std::string> key;
			Value value;
			if (!Key(key) || !ReadValue(value, depth) || !Separator()) return false;
		}
		return Expect('}');
	}

	// A fighter's table whose `{` was read: its code, its name when it has one, its costume count.
	bool FighterEntry(const std::string& where, ListedFighter& fighter)
	{
		std::set<std::string> keys;
		bool coded = false, counted = false;
		for (;;) {
			const Token* next = Peek(0);
			if (!next) return false;
			if (next->Is('}')) break;
			const int line = next->line;
			std::optional<std::string> key;
			Value value;
			if (!Key(key)) return false;
			if (!key) return Fail(At(line, where + " has a value without a key"));
			if (!keys.insert(*key).second) return Fail(At(line, where + " gives " + *key + " twice"));
			if (!ReadValue(value, 1) || !Separator()) return false;
			if (*key == "code" && value.type == Value::Type::String) {
				fighter.code = std::move(value.text);
				coded = true;
			} else if (*key == "name" && value.type == Value::Type::String) {
				fighter.name = std::move(value.text);
			} else if (*key == "costume_num" && value.type == Value::Type::Whole) {
				fighter.costumes = value.whole;
				counted = true;
			}
		}
		if (!coded) return Fail(where + ": missing or wrong code");
		if (!counted) return Fail(where + ": missing or wrong costume_num");
		return Expect('}');
	}

	Lexer lexer_;
	std::deque<Token> ahead_;
	std::string error_;
};

} // namespace

Listing ListedFighters(std::string_view constLua)
{
	Reader reader(constLua);
	Listing listing;
	if (!reader.FindTable("charas") || !reader.Fighters(listing.fighters)) {
		listing.fighters.clear();
		listing.error = reader.Error();
	}
	return listing;
}

} // namespace sfxte::roster
