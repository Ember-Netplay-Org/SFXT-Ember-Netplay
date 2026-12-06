// VoiceOptions (src/game/VoiceOptions.hxx) on fake memory: the option data's per-chara voice vector read by the chara's
// place (its const.lua `charas` index), and every value or shape the reader must refuse.

#include "game/VoiceOptions.hxx"

#include <cstdint>
#include <cstring>
#include <vector>

#include "test_support.hxx"

using namespace sfxt::game;

namespace {

constexpr std::uintptr_t kBase = 0x100000;
constexpr std::uintptr_t kOptionData = kBase + 0x1000;
constexpr std::uintptr_t kVoices = kBase + 0x2000;

// One flat block of memory the test owns; reads outside it fail as the process reader's do.
class FakeMemory : public MemoryReader {
public:
	FakeMemory() : bytes_(0x4000) {}
	bool Read(std::uintptr_t address, void* out, std::size_t size) const override {
		if (address < kBase || address + size > kBase + bytes_.size()) return false;
		std::memcpy(out, bytes_.data() + (address - kBase), size);
		return true;
	}
	template <class T> void Put(std::uintptr_t address, T value) {
		std::memcpy(bytes_.data() + (address - kBase), &value, sizeof value);
	}

private:
	std::vector<std::uint8_t> bytes_;
};

// The option data with its voice vector at kVoices: `values` are the entries, one per chara.
FakeMemory Options(const std::vector<std::uint32_t>& values) {
	FakeMemory memory;
	memory.Put<std::uint32_t>(kOptionData + voiceoptions::kVoicesBegin, static_cast<std::uint32_t>(kVoices));
	memory.Put<std::uint32_t>(kOptionData + voiceoptions::kVoicesEnd, static_cast<std::uint32_t>(kVoices + 4 * values.size()));
	for (std::size_t i = 0; i < values.size(); ++i) memory.Put<std::uint32_t>(kVoices + 4 * i, values[i]);
	return memory;
}

void ReadsEachVoice() {
	const FakeMemory memory = Options({0, 1, 2, 1});
	CHECK(ReadVoice(memory, kOptionData, 0) == Voice::Default);
	CHECK(ReadVoice(memory, kOptionData, 1) == Voice::Japanese);
	CHECK(ReadVoice(memory, kOptionData, 2) == Voice::English);
	CHECK(ReadVoice(memory, kOptionData, 3) == Voice::Japanese);
}

void RefusesWhatTheOptionsCannotHold() {
	// A value the game does not use (3): the entry is not a voice.
	CHECK(!ReadVoice(Options({3}), kOptionData, 0));
	// A place past the vector, and a place below zero.
	CHECK(!ReadVoice(Options({0, 1}), kOptionData, 2));
	CHECK(!ReadVoice(Options({0, 1}), kOptionData, -1));
	// No option data, or a vector that cannot be read, or one whose end precedes its begin.
	CHECK(!ReadVoice(Options({0}), 0, 0));
	FakeMemory empty;
	CHECK(!ReadVoice(empty, kOptionData, 0));
	FakeMemory reversed;
	reversed.Put<std::uint32_t>(kOptionData + voiceoptions::kVoicesBegin, static_cast<std::uint32_t>(kVoices + 4));
	reversed.Put<std::uint32_t>(kOptionData + voiceoptions::kVoicesEnd, static_cast<std::uint32_t>(kVoices));
	CHECK(!ReadVoice(reversed, kOptionData, 0));
}

} // namespace

int main() {
	ReadsEachVoice();
	RefusesWhatTheOptionsCannotHold();
	return 0;
}
