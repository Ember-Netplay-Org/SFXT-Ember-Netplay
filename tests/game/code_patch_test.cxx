// CodePatch (src/game/CodePatch.hxx): the pattern search, and a patch found, verified, applied and reverted over
// synthetic memory.

#include "game/CodePatch.hxx"

#include <vector>

#include "FakeImage.hxx"
#include "test_support.hxx"

using namespace sfxt::game;
using sfxt_test::ExecMemory;
using sfxt_test::FakeImage;

namespace {

// test eax, eax; jz +0x42; movss xmm2, [eax+0xA0]; then a wildcard-sized hole (an absolute address): the shape of the
// projectile camera patch, which turns the jz (74) into a jmp (EB).
const short kPattern[] = {0x85, 0xC0, 0x74, 0x42, 0xF3, 0x0F, 0x10, 0x90, 0xA0, 0x00, 0x00, 0x00, 0xA1, -1, -1, -1, -1, 0xC3};
const std::uint8_t kCode[] = {0x85, 0xC0, 0x74, 0x42, 0xF3, 0x0F, 0x10, 0x90, 0xA0, 0x00, 0x00, 0x00, 0xA1, 0x10, 0x20, 0x30, 0x40, 0xC3};
const std::uint8_t kJmp[] = {0xEB};

void PutCode(ExecMemory& memory, std::size_t at) {
	std::memcpy(memory.At(at), kCode, sizeof kCode);
}

void FindCodeCountsMatchesAndHonoursWildcards() {
	ExecMemory memory(0x1000);
	std::span<std::uint8_t> region(memory.At(0), memory.Size());
	CHECK_EQ(FindCode(kPattern, region).count, std::size_t(0));
	PutCode(memory, 0x100);
	CodeMatch one = FindCode(kPattern, region);
	CHECK_EQ(one.count, std::size_t(1));
	CHECK(one.first == memory.At(0x100));
	PutCode(memory, 0x300);
	CHECK_EQ(FindCode(kPattern, region).count, std::size_t(2));
	CHECK(FindCode(kPattern, region).first == memory.At(0x100)); // the first one
	CHECK_EQ(FindCode({}, region).count, std::size_t(0));       // an empty pattern finds nothing
	// A pattern the size of the region still matches at 0; one byte longer cannot.
	CHECK_EQ(FindCode(kPattern, region.subspan(0x100, sizeof kCode)).count, std::size_t(1));
	CHECK_EQ(FindCode(kPattern, region.subspan(0x100, sizeof kCode - 1)).count, std::size_t(0));
}

void FindCodeInImageSearchesExecutableSectionsOnly() {
	FakeImage image(0x1234);
	PutCode(image, 0x2000);
	CodeMatch match = FindCodeInImage(kPattern, image.At(0));
	CHECK_EQ(match.count, std::size_t(1));
	CHECK(match.first == image.At(0x2000));
	// The headers are no code: a pattern made of the DOS signature is not found though the bytes are there.
	const short mz[] = {'M', 'Z'};
	CHECK_EQ(FindCodeInImage(mz, image.At(0)).count, std::size_t(0));
}

void AppliesAndRevertsOverTheExpectedBytes() {
	ExecMemory memory(0x1000);
	PutCode(memory, 0x200);
	CodePatch patch("camera", kPattern, 2, kJmp);
	CHECK(patch.Find({memory.At(0), memory.Size()}) == CodePatch::Found::Found);
	CHECK(patch.Site() == memory.At(0x202));
	CHECK(!patch.IsApplied());
	CHECK(patch.Apply() == CodePatch::Applied::Ok);
	CHECK(patch.IsApplied());
	CHECK_EQ(int(*memory.At(0x202)), 0xEB);
	CHECK_EQ(int(*memory.At(0x203)), 0x42); // only the one byte
	CHECK(patch.Apply() == CodePatch::Applied::AlreadyApplied);
	CHECK(patch.Revert());
	CHECK(!patch.IsApplied());
	CHECK(std::memcmp(memory.At(0x200), kCode, sizeof kCode) == 0);
	CHECK(!patch.Revert()); // nothing to put back
	CHECK(patch.Apply() == CodePatch::Applied::Ok); // and it can go on again
}

void RefusesWhenTheSiteIsNotWhatItWasMadeFor() {
	ExecMemory memory(0x1000);
	PutCode(memory, 0x200);
	CodePatch patch("camera", kPattern, 2, kJmp);
	CHECK(patch.Apply() == CodePatch::Applied::NotFound); // never found
	CHECK(patch.Find({memory.At(0), memory.Size()}) == CodePatch::Found::Found);
	*memory.At(0x202) = 0x75; // somebody else changed the byte between Find and Apply
	CHECK(patch.Apply() == CodePatch::Applied::Mismatch);
	CHECK_EQ(int(*memory.At(0x202)), 0x75); // untouched
	*memory.At(0x202) = 0x74;
	CHECK(patch.Apply() == CodePatch::Applied::Ok);
	*memory.At(0x202) = 0x90; // changed after we applied: reverting would overwrite their work
	CHECK(!patch.Revert());
	CHECK_EQ(int(*memory.At(0x202)), 0x90);
}

void FindsExactlyOneSite() {
	ExecMemory memory(0x1000);
	CodePatch patch("camera", kPattern, 2, kJmp);
	CHECK(patch.Find({memory.At(0), memory.Size()}) == CodePatch::Found::NotFound);
	PutCode(memory, 0x100);
	PutCode(memory, 0x400);
	CHECK(patch.Find({memory.At(0), memory.Size()}) == CodePatch::Found::Ambiguous);
	CHECK(patch.Site() == nullptr);
	CHECK(patch.Apply() == CodePatch::Applied::NotFound);
	std::memset(memory.At(0x400), 0, sizeof kCode);
	CHECK(patch.Find({memory.At(0), memory.Size()}) == CodePatch::Found::Found);
}

void RefusesAPatchOverWildcardsOrOutsideThePattern() {
	ExecMemory memory(0x1000);
	PutCode(memory, 0x100);
	const std::uint8_t four[] = {0, 0, 0, 0};
	CodePatch overWildcard("hole", kPattern, 13, four); // bytes 13..16 are -1 in the pattern
	CHECK(overWildcard.Find({memory.At(0), memory.Size()}) == CodePatch::Found::NotFound);
	CodePatch pastTheEnd("end", kPattern, sizeof kPattern - 1, std::span<const std::uint8_t>(four, 2));
	CHECK(pastTheEnd.Find({memory.At(0), memory.Size()}) == CodePatch::Found::NotFound);
	CodePatch empty("empty", kPattern, 0, {});
	CHECK(empty.Find({memory.At(0), memory.Size()}) == CodePatch::Found::NotFound);
}

void PatchesLongerThanOneByteRestoreTheirOriginals() {
	ExecMemory memory(0x1000);
	PutCode(memory, 0x100);
	const std::uint8_t nops[] = {0x90, 0x90};
	CodePatch patch("nops", kPattern, 0, nops);
	CHECK(patch.FindInImage(FakeImage(0).At(0)) == CodePatch::Found::NotFound);
	CHECK(patch.Find({memory.At(0), memory.Size()}) == CodePatch::Found::Found);
	CHECK(patch.Apply() == CodePatch::Applied::Ok);
	CHECK_EQ(int(*memory.At(0x100)), 0x90);
	CHECK_EQ(int(*memory.At(0x101)), 0x90);
	CHECK(patch.Revert());
	CHECK_EQ(int(*memory.At(0x100)), 0x85);
	CHECK_EQ(int(*memory.At(0x101)), 0xC0);
}

} // namespace

int main() {
	FindCodeCountsMatchesAndHonoursWildcards();
	FindCodeInImageSearchesExecutableSectionsOnly();
	AppliesAndRevertsOverTheExpectedBytes();
	RefusesWhenTheSiteIsNotWhatItWasMadeFor();
	FindsExactlyOneSite();
	RefusesAPatchOverWildcardsOrOutsideThePattern();
	PatchesLongerThanOneByteRestoreTheirOriginals();
	std::puts("code_patch_test: ok");
	return 0;
}
