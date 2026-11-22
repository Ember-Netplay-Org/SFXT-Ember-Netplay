// The checksum's camera-facing projectile rows (net/ProjectileFacing.hxx): only rows 0..2 of the matrix, only in the
// camera mode, never the position row or the projectile's per-machine words.
#include "net/ProjectileFacing.hxx"
#include "test_support.hxx"

#include <array>
#include <cstdio>

using namespace sfxt::net;

namespace {

using State = std::array<unsigned char, 0x578>; // a projectile memento (1404 bytes) less its vftable

State Filled() {
	State s;
	for (std::size_t i = 0; i < s.size(); ++i) s[i] = static_cast<unsigned char>(i | 1);
	return s;
}

void RowsAreTheMatrixRows() {
	// Memento +0x70 (actor +0xC0) is state byte +0x6C; three 16-byte rows, the position row (+0x9C) after them.
	CHECK_EQ(kProjectileRowsBegin + 4, std::size_t{0x70});
	CHECK_EQ(kProjectileRowsEnd - kProjectileRowsBegin, std::size_t{48});
	// The rows the lab saw differ (+0x6C..+0x96) are inside; the per-machine words of System.cxx (0xBC, 0xC0, ...) are not.
	CHECK(kProjectileRowsBegin <= 0x6C && 0x97 < kProjectileRowsEnd);
	CHECK(kProjectileRowsEnd <= 0xBC);
}

void OnlyTheCameraModeSkips() {
	for (unsigned char facing : {0, 2, 3}) {
		State s = Filled();
		SkipCameraRows(s.data(), s.size(), facing);
		CHECK(s == Filled());
	}
	State s = Filled();
	SkipCameraRows(s.data(), s.size(), kFacesCamera);
	for (std::size_t i = 0; i < s.size(); ++i)
		CHECK_EQ(s[i], i >= kProjectileRowsBegin && i < kProjectileRowsEnd ? 0 : Filled()[i]);
	State shortState = Filled();
	SkipCameraRows(shortState.data(), 0x90, kFacesCamera); // too short to be a projectile's: left
	CHECK(shortState == Filled());
}

} // namespace

int main() {
	RowsAreTheMatrixRows();
	OnlyTheCameraModeSkips();
	std::puts("SfxtProjectileFacing: ok");
	return 0;
}
