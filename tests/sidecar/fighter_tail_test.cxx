// The fighter tail's restore (net/FighterTail.hxx): every byte comes back from the save but the heap-holding words,
// which stay live; the windows are in order, inside the tail, and apart.
#include "net/FighterTail.hxx"
#include "test_support.hxx"

#include <array>
#include <cstdio>
#include <vector>

using namespace sfxt::net;

namespace {

constexpr std::size_t kSize = kFighterTailEnd - kFighterTailBegin;
using Tail = std::array<unsigned char, kSize>;

bool Live(std::size_t actorOffset) {
	for (const LiveWords& w : kFighterTailLive)
		if (actorOffset >= w.begin && actorOffset < w.end) return true;
	return false;
}

void WindowsAreSound() {
	std::size_t last = kFighterTailBegin;
	for (const LiveWords& w : kFighterTailLive) {
		CHECK(w.begin >= last && w.begin < w.end && w.end <= kFighterTailEnd);
		CHECK_EQ(w.begin % 4, std::size_t{0});
		CHECK_EQ(w.end % 4, std::size_t{0});
		last = w.end;
	}
	CHECK(Live(0x3698) && Live(0x369C) && Live(0x36A0)); // the hit vector's three words
	CHECK(!Live(0x36A4) && !Live(0x1C30) && !Live(0x371C));
}

void RestoreKeepsTheLiveWords() {
	Tail saved, live;
	for (std::size_t i = 0; i < kSize; ++i) {
		saved[i] = static_cast<unsigned char>(i);
		live[i] = static_cast<unsigned char>(i ^ 0x5A);
	}
	std::vector<std::size_t> kept;
	Tail block = live;
	RestoreFighterTail(block.data(), saved.data(), kSize, [&](const LiveWords& w) { kept.push_back(w.begin); });
	for (std::size_t i = 0; i < kSize; ++i) CHECK_EQ(block[i], Live(kFighterTailBegin + i) ? live[i] : saved[i]);
	CHECK_EQ(kept.size(), std::size_t{4});
	// Nothing told when the live words equal the saved ones (no reallocation since the save).
	Tail same = saved;
	kept.clear();
	RestoreFighterTail(same.data(), saved.data(), kSize, [&](const LiveWords& w) { kept.push_back(w.begin); });
	CHECK(kept.empty());
	CHECK(same == saved);
}

} // namespace

int main() {
	WindowsAreSound();
	RestoreKeepsTheLiveWords();
	std::puts("SfxtFighterTail: ok");
	return 0;
}
