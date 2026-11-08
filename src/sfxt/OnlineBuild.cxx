#include "OnlineBuild.hxx"

#include <cstring>

namespace sfxt {
namespace {

// Community Fix v1.1 (fc1d9604, same code as retail 1.4 13d70093): every value checked OK by RX2 in fix11.i64
// (docs/design/online/ADDRESSES.md, verify_online_addresses.py, 2026-11-08), by Hex-Rays and masked byte windows
// against Steam. Steam unpacked (662b50cd): the sources the Community column was ported from (BATTLE_INPUT, RTTI
// names in steam.i64); RX2 also checked the Steam patch-site bytes (75 at the jump, 6A 01 at the push) and the
// vftable's class by RTTI. The single-instance rows sit at the same function offsets in both (+0x1D4/+0x1D9 into
// C sub_56C480 / S sub_56C930).
constexpr OnlineBuild kOnlineBuilds[] = {
	{"Steam", 0x56CB04, 0x56CB09, 0x7FE4F9, 0xE3EFEC, 0x828230, 0x8287F0, 0x827900, 0x11C7814},
	{"Community Fix v1.1", 0x56C654, 0x56C659, 0x7F92F9, 0xE39FBC, 0x823040, 0x823600, 0x822710, 0x11C1614},
};

} // namespace

const OnlineBuild* FindOnlineBuild(const char* buildName) {
	if (!buildName) return nullptr;
	for (const OnlineBuild& b : kOnlineBuilds)
		if (!strcmp(b.name, buildName)) return &b;
	return nullptr;
}

} // namespace sfxt
