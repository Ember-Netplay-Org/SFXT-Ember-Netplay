// The lab's sound queue check (net/SoundQueueMap.hxx): null and heap-like block pointers pass; the crash's 0x60 and
// the text a reused map held ("1.dl") are caught at their slot.
#include "net/SoundQueueMap.hxx"
#include "test_support.hxx"

#include <cstdint>
#include <cstdio>
#include <cstring>

using namespace sfxt::net;

int main() {
	std::uint32_t map[81] = {};
	CHECK_EQ(BadMapSlot(map, 81), -1L);
	map[0] = 0x1804E300;
	map[40] = 0x22065090;
	CHECK_EQ(BadMapSlot(map, 81), -1L);
	map[17] = 0x60; // the crash's slot value
	CHECK_EQ(BadMapSlot(map, 81), 17L);
	CHECK_EQ(BadMapSlot(map, 17), -1L); // a slot past the size is not looked at
	map[17] = 0;
	std::memcpy(&map[60], "1.dl", 4); // I-CMG1's slot
	CHECK_EQ(BadMapSlot(map, 81), 60L);
	CHECK(kMaxDequeMap > 81);
	std::puts("SfxtSoundQueueMap: ok");
	return 0;
}
