#include "lab/Coverage.hxx"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <vector>

#include "game/battle/EngineCalls.hxx"
#include "lab/Readable.hxx"

namespace sfxt::lab {
namespace {

// An MSVC 2010 std::string (the scene request's layout: text or its pointer +0, size +0x10, capacity +0x14).
constexpr std::size_t kStringSize = 0x10, kStringCapacity = 0x14, kStringBytes = 0x1C, kInline = 16, kLongestName = 48;

// The text of the std::string at `at` when it reads as a name (printable, 2..kLongestName characters), else empty.
std::string NameAt(const std::uint8_t* at) {
	if (Readable(at, kStringBytes) < kStringBytes) return {};
	std::uint32_t size = 0, capacity = 0;
	std::memcpy(&size, at + kStringSize, sizeof size);
	std::memcpy(&capacity, at + kStringCapacity, sizeof capacity);
	if (size < 2 || size > kLongestName || capacity < size) return {};
	const std::uint8_t* text = at;
	if (capacity >= kInline) {
		std::uint32_t pointer = 0;
		std::memcpy(&pointer, at, sizeof pointer);
		text = reinterpret_cast<const std::uint8_t*>(static_cast<std::uintptr_t>(pointer));
		if (Readable(text, size) < size) return {};
	}
	std::string name(reinterpret_cast<const char*>(text), size);
	for (const char c : name)
		if (c < 0x20 || c >= 0x7F) return {};
	return name;
}

// The posted object's name: a std::string at one of the offsets event objects keep it (the object may be the string
// itself; the Match director's handler reads +0xC), directly or behind a pointer (a shared_ptr's object). Empty when none
// reads as one.
std::string PostedName(const void* what) {
	constexpr std::size_t kOffsets[] = {0x0, 0xC, 0x8, 0x4, 0x10};
	for (int indirect = 0; indirect < 2 && what; ++indirect) {
		const auto* object = static_cast<const std::uint8_t*>(what);
		for (const std::size_t offset : kOffsets) {
			if (std::string name = NameAt(object + offset); !name.empty()) return name;
		}
		std::uint32_t inner = 0;
		if (Readable(what, sizeof inner) < sizeof inner) return {};
		std::memcpy(&inner, what, sizeof inner);
		what = reinterpret_cast<const void*>(static_cast<std::uintptr_t>(inner));
	}
	return {};
}

// A posted object that carries no readable name: its first eight bytes, in hex and as text.
std::string BytesOf(const void* what) {
	std::uint8_t bytes[8] = {};
	if (Readable(what, sizeof bytes) < sizeof bytes) return "unreadable";
	std::memcpy(bytes, what, sizeof bytes);
	char text[48];
	int at = std::snprintf(text, sizeof text, "bytes ");
	for (const std::uint8_t b : bytes) at += std::snprintf(text + at, sizeof text - static_cast<std::size_t>(at), "%02x", b);
	at += std::snprintf(text + at, sizeof text - static_cast<std::size_t>(at), " '");
	for (const std::uint8_t b : bytes) text[at++] = b >= 0x20 && b < 0x7F ? static_cast<char>(b) : '.';
	text[at++] = 0x27; // the closing quote
	text[at] = 0;
	return text;
}

// The Match director's tallies (S 0x81A930): a bitset at +0xD4, then four fighters' 14 words from +0xD8. Each word by what
// the handler counts into it: an "Attack" event by the attacker's move flags (its +0x94: 0x20, 0x40, 0x80, 0x100, 0x2;
// 0x2000 while the fighter's command-gem bit is set, which it clears), "Gem" events (two kinds), "AssaultStart",
// "PandoraStart", "Reversal", the recovery group, "Counter", and the round-won message (dword_11CC454).
constexpr std::size_t kTallyBits = 0xD4, kTallies = 0xD8;
constexpr std::size_t kRoundEndKind = 0x4D8; // the time state's
constexpr const char* kTallyNames[] = {"attack 0x20", "attack 0x40", "attack 0x80", "attack 0x100", "attack 0x2", "gem command hit",
                                       "gem other", "gem", "AssaultStart", "PandoraStart", "Reversal", "recoveries", "Counter",
                                       "rounds won"};

} // namespace

void Coverage::Begin() {
	battle_.clear();
	request_.clear();
	roundEndCounted_ = false;
	tallies_ = {};
	teams_.Begin();
	ended_ = false;
}

void Coverage::Count(std::string key) {
	if (ended_) return;
	if (frame_ >= 0 && battle_[key] < kTracedPerKey) netplay::Logf(log_, "coverage: frame %d: %s", frame_, key.c_str());
	++battle_[key];
	++run_[std::move(key)];
}

void Coverage::Request(const std::uint8_t* request, const game::BattleSystem& s) {
	std::string name = NameAt(request);
	if (name.empty() || name == request_) return;
	if (request_ == "Finish") CountRoundEnd(s);
	if (name == "Fight") roundEndCounted_ = false;
	request_ = name;
	Count("flow " + name);
	ReadTallies(s);
}

// How the round ended (the time state's round-end kind, +0x4D8: what Flow::Main::RoundOver reads to choose a floor change),
// once per round: at the request after its Finish, or at the battle's end when the match ended with that round (the
// values seen so far: EMBER_ROLLBACK_INGAME.md, coverage table).
void Coverage::CountRoundEnd(const game::BattleSystem& s) {
	void* time = s.Find(s.Addresses().objects.timeDirector);
	const std::uint8_t* state = time ? game::GameEngineCalls(s.Addresses()).TimeState(time) : nullptr;
	if (!state) return;
	std::uint32_t kind = 0;
	std::memcpy(&kind, state + kRoundEndKind, sizeof kind);
	Count("round end kind " + std::to_string(kind));
	roundEndCounted_ = true;
}

void Coverage::ReadTallies(const game::BattleSystem& s) {
	s.ForEachObject([&](void* object) {
		if (!s.Is(object, s.Addresses().objects.matchDirector)) return;
		const auto* director = static_cast<const std::uint8_t*>(object);
		tallies_.read = true;
		std::memcpy(&tallies_.bits, director + kTallyBits, sizeof tallies_.bits);
		std::memcpy(tallies_.words.data(), director + kTallies, sizeof tallies_.words);
	});
}

void Coverage::LogTallies(unsigned battle) {
	if (!tallies_.read) {
		netplay::Logf(log_, "coverage: battle %u: match tallies never read (no Match director at a scene change)", battle);
		return;
	}
	static_assert(std::size(kTallyNames) == kTallyWords);
	for (std::size_t fighter = 0; fighter < kTalliedFighters; ++fighter) {
		std::string words;
		for (std::size_t w = 0; w < kTallyWords; ++w) {
			const std::uint32_t value = tallies_.words[fighter][w];
			if (!value) continue;
			words += (words.empty() ? "" : ", ") + std::string(kTallyNames[w]) + " " + std::to_string(value);
			run_["fighters' " + std::string(kTallyNames[w])] += static_cast<int>(value);
		}
		netplay::Logf(log_, "coverage: battle %u: match tallies fighter %zu: %s (command gem bits %x)", battle, fighter,
		              words.empty() ? "nothing" : words.c_str(), tallies_.bits);
	}
}

void Coverage::Posted(game::BattleEffects::StagePost kind, const void* what) {
	const char* prefix = kind == game::BattleEffects::StagePost::Signal ? "signal " : "message ";
	std::string name = PostedName(what);
	Count(prefix + (name.empty() ? BytesOf(what) : name));
}

// The counts as lines short enough for the log's line buffer (NetplayLog: 512 bytes), each "key n, key n, ...".
std::vector<std::string> Coverage::Lines(const Counts& counts) {
	constexpr std::size_t kLongest = 400;
	std::vector<std::string> lines(1);
	for (const auto& [key, n] : counts) {
		std::string item = key + " " + std::to_string(n);
		if (!lines.back().empty() && lines.back().size() + 2 + item.size() > kLongest) lines.emplace_back();
		lines.back() += (lines.back().empty() ? "" : ", ") + item;
	}
	if (lines.back().empty()) lines.back() = "nothing";
	return lines;
}

void Coverage::End(unsigned battle, const game::BattleSystem& s, std::optional<int> winnerSide) {
	if (ended_) return;
	if (!roundEndCounted_) CountRoundEnd(s); // the match's last round: its result comes before the next request
	if (winnerSide) Count(*winnerSide < 0 ? "match draw" : "match won by side " + std::to_string(*winnerSide));
	for (auto& [key, n] : teams_.Counts()) {
		battle_[key] += n;
		if (key.starts_with("gauge")) run_[key] = std::max(run_[key], n);
		else run_[key] += n;
	}
	ended_ = true;
	++battles_;
	for (const std::string& line : Lines(battle_)) netplay::Logf(log_, "coverage: battle %u: %s", battle, line.c_str());
	ReadTallies(s);
	LogTallies(battle);
	for (const std::string& line : Lines(run_)) netplay::Logf(log_, "coverage: the run's %u battles: %s", battles_, line.c_str());
}

} // namespace sfxt::lab
