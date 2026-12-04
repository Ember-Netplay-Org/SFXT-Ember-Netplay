#include "lab/Coverage.hxx"

#include <cstdio>
#include <cstring>

#include "game/BattleAddresses.hxx"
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

// The posted object's name: a std::string at one of the offsets event objects keep it (the Match director's handler
// reads +0xC), directly or behind a pointer (a shared_ptr's object). Empty when none reads as one.
std::string PostedName(const void* what) {
	constexpr std::size_t kOffsets[] = {0xC, 0x8, 0x4, 0x10};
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

// The vftable of the posted object (or of the object it points at), as a preferred-base address: the class of an event
// that carries no readable name.
std::string ClassOf(const void* what) {
	std::uint32_t words[2] = {};
	if (Readable(what, sizeof words) < sizeof words) return "unreadable";
	std::memcpy(words, what, sizeof words);
	const auto image = reinterpret_cast<std::uintptr_t>(game::MainImage());
	char text[32];
	std::snprintf(text, sizeof text, "class %08X", static_cast<unsigned>(words[0] - image + game::kPreferredBase));
	return text;
}

// The Match director's tallies (S 0x81A930): a bitset at +0xD4, then four fighters' 14 words from +0xD8.
constexpr std::size_t kTallyBits = 0xD4, kTallies = 0xD8, kTallyWords = 14, kTalliedFighters = 4;

} // namespace

void Coverage::Begin() {
	battle_.clear();
	request_.clear();
	ended_ = false;
}

void Coverage::Count(std::string key) {
	if (ended_) return;
	if (frame_ >= 0 && battle_[key] < kTracedPerKey) netplay::Logf(log_, "coverage: frame %d: %s", frame_, key.c_str());
	++battle_[key];
	++run_[std::move(key)];
}

void Coverage::Request(const std::uint8_t* request) {
	std::string name = NameAt(request);
	if (name.empty() || name == request_) return;
	request_ = name;
	Count("flow " + name);
}

void Coverage::Posted(game::BattleEffects::StagePost kind, const void* what) {
	const char* prefix = kind == game::BattleEffects::StagePost::Signal ? "signal " : "message ";
	std::string name = PostedName(what);
	Count(prefix + (name.empty() ? ClassOf(what) : name));
}

std::string Coverage::Line(const Counts& counts) {
	std::string line;
	for (const auto& [key, n] : counts) line += (line.empty() ? "" : ", ") + key + " " + std::to_string(n);
	return line.empty() ? "nothing" : line;
}

void Coverage::End(unsigned battle, const game::BattleSystem& s) {
	if (ended_) return;
	ended_ = true;
	++battles_;
	netplay::Logf(log_, "coverage: battle %u: %s", battle, Line(battle_).c_str());
	s.ForEachObject([&](void* object) {
		if (!s.Is(object, s.Addresses().objects.matchDirector)) return;
		const auto* director = static_cast<const std::uint8_t*>(object);
		std::uint32_t bits = 0;
		std::memcpy(&bits, director + kTallyBits, sizeof bits);
		for (std::size_t fighter = 0; fighter < kTalliedFighters; ++fighter) {
			std::string words;
			for (std::size_t w = 0; w < kTallyWords; ++w) {
				std::uint32_t value = 0;
				std::memcpy(&value, director + kTallies + (fighter * kTallyWords + w) * sizeof value, sizeof value);
				words += (w ? " " : "") + std::to_string(value);
			}
			netplay::Logf(log_, "coverage: battle %u: match tallies fighter %zu: %s (bits %x)", battle, fighter, words.c_str(), bits);
		}
	});
	netplay::Logf(log_, "coverage: the run's %u battles: %s", battles_, Line(run_).c_str());
}

} // namespace sfxt::lab
