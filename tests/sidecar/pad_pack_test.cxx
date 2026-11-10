// One GGPO input per machine (BUILD_PLAN D3): the lowest owned slot's pad in the low 16 bits, the second in the high 16,
// and every machine's input unpacks back into the right slots for 1v1, a local pair and 2v2.
#include "net/PadPack.hxx"
#include "test_support.hxx"

using namespace sfxt::net;

namespace {

void MaskHelpers() {
	CHECK_EQ(SlotCount(0), 0);
	CHECK_EQ(SlotCount(0b1010), 2);
	CHECK_EQ(SlotCount(0xF), 4);
	CHECK_EQ(LowestSlot(0), -1);
	CHECK_EQ(LowestSlot(0b1000), 3);
	CHECK_EQ(LowestSlot(0b0110), 1);
	CHECK(!PackableMask(0));
	CHECK(PackableMask(0b0001));
	CHECK(PackableMask(0b1001));
	CHECK(!PackableMask(0b0111)); // three local fighters do not fit one input
	CHECK(!PackableMask(0b10000)); // no fifth slot
}

void OneSlotUsesTheLowHalf() {
	const SlotPads pads{0x1111, 0x2222, 0x3333, 0x4444};
	CHECK_EQ(PackMachineInput(0b0001, pads), 0x00001111u);
	CHECK_EQ(PackMachineInput(0b0100, pads), 0x00003333u);
}

void TwoSlotsLowestFirst() {
	const SlotPads pads{0x1111, 0x2222, 0x3333, 0x4444};
	CHECK_EQ(PackMachineInput(0b0101, pads), 0x33331111u);
	CHECK_EQ(PackMachineInput(0b1010, pads), 0x44442222u);
	CHECK_EQ(PackMachineInput(0b1100, pads), 0x44443333u);
}

void PadsAreTruncatedTo16Bits() {
	const SlotPads pads{0xABCD1234, 0xFFFF5678, 0, 0};
	CHECK_EQ(PackMachineInput(0b0011, pads), 0x56781234u);
}

void OverfullMaskPacksOnlyTwo() {
	const SlotPads pads{1, 2, 3, 4};
	CHECK_EQ(PackMachineInput(0b0111, pads), 0x00020001u);
}

void RoundTrip1v1() {
	// Player 1 owns slot 0, player 2 slot 1.
	const uint32_t masks[] = {0b01, 0b10};
	const SlotPads local1{0x0010, 0, 0, 0}, local2{0, 0x0200, 0, 0};
	const uint32_t inputs[] = {PackMachineInput(masks[0], local1), PackMachineInput(masks[1], local2)};
	const SlotPads all = UnpackSlotPads(masks, inputs, 2);
	CHECK_EQ(all[0], 0x0010u);
	CHECK_EQ(all[1], 0x0200u);
	CHECK_EQ(all[2], 0u);
	CHECK_EQ(all[3], 0u);
}

void RoundTripLocalPair() {
	// A machine with slots 0 and 2 against a machine with slot 1 and one with slot 3.
	const uint32_t masks[] = {0b0101, 0b0010, 0b1000};
	const SlotPads a{0xA0, 0, 0xA2, 0}, b{0, 0xB1, 0, 0}, c{0, 0, 0, 0xC3};
	const uint32_t inputs[] = {PackMachineInput(masks[0], a), PackMachineInput(masks[1], b), PackMachineInput(masks[2], c)};
	const SlotPads all = UnpackSlotPads(masks, inputs, 3);
	CHECK_EQ(all[0], 0xA0u);
	CHECK_EQ(all[1], 0xB1u);
	CHECK_EQ(all[2], 0xA2u);
	CHECK_EQ(all[3], 0xC3u);
}

void RoundTrip2v2() {
	const uint32_t masks[] = {0b0001, 0b0010, 0b0100, 0b1000};
	uint32_t inputs[4];
	for (int i = 0; i < 4; ++i) {
		SlotPads local{};
		local[i] = 0xF000u | static_cast<uint32_t>(i);
		inputs[i] = PackMachineInput(masks[i], local);
	}
	const SlotPads all = UnpackSlotPads(masks, inputs, 4);
	for (int i = 0; i < 4; ++i) CHECK_EQ(all[i], 0xF000u | static_cast<uint32_t>(i));
}

void UnownedSlotsReadZero() {
	const uint32_t masks[] = {0b0001};
	const uint32_t inputs[] = {0xFFFFFFFFu}; // a high half the machine does not own a slot for
	const SlotPads all = UnpackSlotPads(masks, inputs, 1);
	CHECK_EQ(all[0], 0xFFFFu);
	CHECK_EQ(all[1], 0u);
	CHECK_EQ(all[2], 0u);
}

} // namespace

int main() {
	MaskHelpers();
	OneSlotUsesTheLowHalf();
	TwoSlotsLowestFirst();
	PadsAreTruncatedTo16Bits();
	OverfullMaskPacksOnlyTwo();
	RoundTrip1v1();
	RoundTripLocalPair();
	RoundTrip2v2();
	UnownedSlotsReadZero();
	return 0;
}
