// lab/FrameRecord (src/lab/FrameRecord.hxx): the frame record's three line kinds exactly as tools/refdiff.py reads them
// (tools/test_refdiff.py parses the same lines): the frame's facts, each scope's per-part sums, each entry's hash.

#include <string>
#include <vector>

#include "lab/FrameRecord.hxx"
#include "test_support.hxx"

using sfxt::battle::ImagePart;
using sfxt::battle::RegionOwner;
using sfxt::lab::FrameFacts;
using sfxt::lab::PartSum;

namespace {

void TheFrameLineNamesInputsStreamClockAndBothHashes() {
	FrameFacts f;
	f.frame = 889;
	f.ignored = false;
	f.fed = sfxt::netplay::FrameInputs{};
	f.fed->machine[0].pad[0] = 0x0040;
	f.fed->machine[1].pad[0] = 0x1202;
	f.stream = 0x5EED0001u;
	f.clock = 120;
	f.local = 0x0123456789ABCDEFull;
	f.peers = 0xFEDCBA9876543210ull;
	CHECK_EQ(sfxt::lab::FrameLine(f), std::string("f 889 0 0040,1202 5eed0001 120 0123456789abcdef fedcba9876543210\n"));
	f.fed->machines = 4; // a 2v2: every playing machine's pad
	f.fed->machine[3].pad[0] = 0x0800;
	CHECK_EQ(sfxt::lab::FrameLine(f), std::string("f 889 0 0040,1202,0000,0800 5eed0001 120 0123456789abcdef fedcba9876543210\n"));
	FrameFacts first;
	first.ignored = true;
	first.clock = -1;
	CHECK_EQ(sfxt::lab::FrameLine(first), std::string("f 0 1 - 00000000 -1 0000000000000000 0000000000000000\n"));
}

void ThePartsLineSumsEachPartAsOneToken() {
	const PartSum parts[] = {{"Chara::Detail::Actor", 4, 0, 0xAull}, {"E1 input window", 1, 0, 0xBull}, {"Vfx::Impl::Actor", 2, 1, 0}};
	CHECK_EQ(sfxt::lab::PartsLine(12, 'P', parts),
	         std::string("p 12 P Chara::Detail::Actor=4/0/000000000000000a E1_input_window=1/0/000000000000000b "
	                     "Vfx::Impl::Actor=2/1/0000000000000000\n"));
	CHECK_EQ(sfxt::lab::PartsLine(3, 'L', {}), std::string("p 3 L\n"));
}

void TheEntriesLineKeepsTheOrderMet() {
	const ImagePart entries[] = {{"Team::Detail::Actor", 0, 1},
	                             {"Team::Detail::Actor", 1, 0xFFull},
	                             {"E9 embedded seed", 0, 2, {}, {}, false, RegionOwner{0xE3512C, 0x1C2C}},
	                             {"E7 freeze latch", 0, 3, {}, {}, false, RegionOwner{}}};
	CHECK_EQ(sfxt::lab::EntriesLine(7, 'L', entries),
	         std::string("e 7 L Team::Detail::Actor#0=0000000000000001 Team::Detail::Actor#1=00000000000000ff "
	                     "E9_embedded_seed#0@E3512C+1C2C=0000000000000002 E7_freeze_latch#0@0+0=0000000000000003\n"));
}

// A `p` line's sums from a scope's parts: per name in the order first met, stale entries counted apart and left out of
// the sum (they hash 0).
void TheSumsCountEntriesAndStaleOnesPerName() {
	const ImagePart entries[] = {{"Chara::Detail::Actor", 0, 0x10},
	                             {"E9 embedded seed", 0, 2},
	                             {"Chara::Detail::Actor", 1, 0x20},
	                             {"Chara::Detail::Actor", 2, 0, {}, {}, true}};
	std::vector<sfxt::lab::PartSum> sums;
	sfxt::lab::SumParts(entries, sums);
	CHECK_EQ(sums.size(), std::size_t(2));
	CHECK_EQ(std::string(sums[0].what), std::string("Chara::Detail::Actor"));
	CHECK(sums[0].entries == 2 && sums[0].stale == 1 && sums[0].sum == 0x30);
	CHECK(sums[1].entries == 1 && sums[1].stale == 0 && sums[1].sum == 2);
}

} // namespace

int main() {
	TheFrameLineNamesInputsStreamClockAndBothHashes();
	ThePartsLineSumsEachPartAsOneToken();
	TheEntriesLineKeepsTheOrderMet();
	TheSumsCountEntriesAndStaleOnesPerName();
	return 0;
}
