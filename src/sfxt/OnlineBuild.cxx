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
// The fast boot columns (FAST_BOOT.md §3, §5): Community by RTTI (vf38), masked byte windows and capstone in
// fix11.exe (the countdown window `8B 08 85 C9 7E 08 49 89 08`, DialogOpen's `mov ecx,[ebp+0Ch]` id and `ret 30h`;
// re-read for FB on 2026-11-08); Steam by Hex-Rays in fb-steam.i64 (the same bytes at 0x9FC83B). FB also ported every
// fast boot row Community -> Steam with port_addresses.py's masked windows (one match each in the unpacked Steam
// .text, 32-48 bytes): titlePressWait, dialogOpen, the countdown window, and padDevices (C 0x7C9A40, the getter whose
// `mov eax, 11CB7FCh` returns the list; S 0x7CE650, `mov eax, 11D1A24h`) and padAssign (C 0x7A5420 / S 0x7A5C90,
// called by PadPressed C 0x7A5B10 / S 0x7A6380 at C 0x7A5C1A).
constexpr OnlineBuild kOnlineBuilds[] = {
	{"Steam", 0x56CB04, 0x56CB09, 0x7FE4F9, 0xE3EFEC, 0x828230, 0x8287F0, 0x827900, 0x11C7814, 0x9FBFD0, 0x9FC83F, 0x9E4C60, 0x7CE650,
	 0x7A5C90},
	{"Community Fix v1.1", 0x56C654, 0x56C659, 0x7F92F9, 0xE39FBC, 0x823040, 0x823600, 0x822710, 0x11C1614, 0x9F7870, 0x9F80DF,
	 0x9E03A0, 0x7C9A40, 0x7A5420},
};

} // namespace

const OnlineBuild* FindOnlineBuild(const char* buildName) {
	if (!buildName) return nullptr;
	for (const OnlineBuild& b : kOnlineBuilds)
		if (!strcmp(b.name, buildName)) return &b;
	return nullptr;
}

} // namespace sfxt
