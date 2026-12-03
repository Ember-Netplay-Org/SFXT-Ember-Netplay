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
// The room to lobby columns (FLOW, 2026-11-08), Community only, in fix11.i64 (flow-fix11.i64 copy): the poll 0xA84170
// is the task MenuEvent's enter (0xA86A70, MenuEvent vftable 0xE1147C slot 54) registers under "CHECK", Hex-Rays
// (its Transit "RankedMatch"/"EndlessBattle"/"JumbleBattle" by session), `retn 4`; the IListener vftable 0xE11574 by
// RTTI (MenuEvent+0x84), whose slots 3, 4 and 10 are 0xA85780, 0xA864D0 and 0xA83E00 (each `retn 4`; vf4 calls the
// create 0xA86150 with esi = listener - 0x84); 0xA864D0 reads the save data through 0x4089B0 (`mov ecx, eax`, then
// 0x542410 copies [ecx+10h]) and copies its argument to the save's +0x7C (0x42D090, the 0x32-byte create settings);
// 0xA85780 copies its 16 bytes to the save's +0x6C; the save defaults (0xB058F0) set both. 0xAF6960 is RX2's
// SessionSystem getter (ADDRESSES.md of.ss.get); 0xA83E00 reads the finder's results through [AF6960()+16D0h]->vf7
// (0x5CDC70 lea eax,[ecx+8]; retn: thiscall, no hidden return pointer; {begin, end} at +0/+4 of its result, 4-byte
// session pointers; OnlineLobby.cxx kFinderResults, re-read for the FLOW review on 2026-11-09).
// Steam: not ported (0).
// The replay recorder columns (REPLAY, 2026-11-09), Hex-Rays in copies of steam.i64 (RTTI names) and fix11.i64. The
// ReplayIO getter (S 0x80ECD0 / C 0x809AD0) returns the shared_ptr in the global (S 0x11CD638 / C 0x11C7430), made by
// S 0x80EC40 / C 0x809A40, whose ctor (S 0x80EB40 / C 0x809940) writes the ReplayIO vftable (S 0xE4047C by RTTI /
// C 0xE3B44C, `??_7ReplayIO@Battle@SFTK@XG@@6B@`) and builds 4 slots x 5 round streams (S 0x572640 / C 0x571EC0), each
// with a 32-byte codec (S 0xE4AB44 / C 0xE4599C: vf1 reset, vf2 flush, vf3 append, vf4 read; same code in both). The
// Replay::Director vftable is the MementoTable's (S 0xE3F32C / C 0xE3A2FC, its ctor S 0x822BF0 / C 0x81D9F0). The
// Community row was run in the lab (Community Fix v1.1, D:\sfxt-re\tmp\e2e-runs\20261109-0650-replay-lab); the Steam
// row is from static analysis only.
// The notice columns (UNLOCK, 2026-11-09, NOTICES.md): Steam by Hex-Rays in steam.i64 (RTTI names), Community in
// fix11.i64, the two compared byte for byte with relocations masked. dialogManager C 0x40C6B0 / S 0x4168A0: the getter
// every DialogOpen call site calls first, whose object's +0x14 the manager's update (C 0x9E06E0, S 0x9E4FA0) steps
// 1 asked (DialogOpen), 2 shown, 3 close asked, 4 closing, 5 an older one closing first, and 0 once it is gone, with
// the MessageBoxWindow (S vftable 0xE2342C) at +0x0C; the window reads the pads only in state 3 (C 0x9DFBC0 / S vf5 0x9E4480) and its +0x64 is the
// handle DialogOpen returned (the waits C 0x9F2240 / S 0x9F69A0 compare it). mainMenuReady C 0x9F2A30 / S 0x9F7190
// (`mov ecx, 2; push esi; cmp [eax+48h], ecx`): the main menu's notice chain (C 0x9F2A80 / S 0x9F71E0, the GAM_0100,
// TU1_DLG and UNL dialogs) ends in it, and the main menu's enter (C 0x9F3380 / S 0x9F7AE0) calls it at once when there
// is no notice.
// The online select's decide (ROOM-BATTLE, 2026-11-09), Community only, Hex-Rays in a fix11.i64 copy (sfxt-re,
// D:\sfxt-re\tmp\re-room-battle): 0xAB1640 is CharaSelectEvent's IListener (vftable 0xE0F63C) vf6, `retn 4`; it reads
// the slot's Info at [[event+0x88]+8*slot+0x70]+0x38 and sends it (0xAAD3E0, ch6 id 6: costume, colour, code) and
// the confirm (0xAAD4E0, id 7); the remote machine builds the battle from those bytes. The lobby's main task 0xAAA3F0
// (LobbyEvent vftable 0xE0F904; chained by 0xAAA500, `retn 4`) runs every frame of the lobby; its IListener (vftable
// 0xE0F9F8, at +0x84) vf0 0xAA91D0 is the menu's Ready (0xAB4B40 calls it with nothing pushed), which sends the
// session's Ready (vf26) only when 0xAA8380 finds this machine among the lobby's competitors (+0x8E0). The lobby pairs
// the first two units of its queue (0xBAD270, member order; the loser is requeued at the back after a battle, 0xA9A790)
// and a not-Ready side is requeued after a 1500-frame countdown. The select's timer (task at +0xB8, 0xAAE310) ends in
// its IListener vf14 0xAB0410, which decides the slot under the cursor through 0xAB0380 (usercall, edi the slot, the
// event pushed); the test PC run 20261109-2340-room-battle r1 never reached vf6 (the timer picked every slot). Static
// only. Steam: 0.
// The direct lobby entry's columns (HOOKS, 2026-11-10), Community only, static: Hex-Rays and disassembly in a fix11.i64
// copy (D:\sfxt-re\tmp\ida-online\hooks-fix11.i64, scripts and dumps beside it; LOBBY_HOOKS.md) and vftables by RTTI
// (flow\fix11_rtti.json); ADDRESSES.md "HOOKS" has each one with its excerpt. The root: the flow manager's +0xC (copied
// from +4 by C 0xAF6310, read by the getter 0xBC5560), checked by ProdGameRoot's vftable; its abort 0xBA7B70 and Launch
// 0xBA7C50 as App_InviteAccepted (0xB36320) calls them, whose out it releases with 0x412D90 (eax = &out); a row lookup
// miss returns 0x132E360 (the launch has aborted its child by then). Game_XLive's vftable slots 0/2/6 are 0x5395D0
// (`this[6]`), 0x7BC340 and 0x7BAAA0; Partner_XLive's vf10 is 0x7B8810; Session_XLive's vf12 0x539ED0, vf26 0x7BFC60,
// Player_XLive's (vftable 0xE41C9C) vf7 0x537940 (`(this[3] >> 1) & 1`). The criteria's fighter index: 0xA864D0 finds the create
// settings' +0x10 string among the table's 55 codes (0x412EB0, from RYU). Steam: 0.
// The room's pairing columns (2V2, 2026-11-10), Community only, static: Hex-Rays and disassembly in a fix11.i64 copy
// (D:\sfxt-re\tmp\ida-online\twov2-fix11.i64, its scripts and dumps in ..\twov2\); ADDRESSES.md "2V2" has each with its
// excerpt. 0x42A400 (`add ecx, 8F0h; call 0x49B1B0`, `retn 4`) locks LobbyEvent+0x8F0 into the out shared_ptr, as Form
// Team (0xAA901F, ecx the event) and the menu enables (0xAA8500) take the lobby model; the queue fill 0xBAD270 (`mov
// edi, ecx`, `retn`; each of its six callers `add esp, 4`) pairs the first two units of model+0x7F0; 0xADCB70 (edi the
// model, `retn 4`; the Ready countdown's 0xAA89D7 and the battle's loser 0xA9A85C) sends a player to the back; 0xAA8F30
// is the LobbyEvent IListener's (vftable 0xE0F9F8) slot 10, `retn 4`; 0x9DDA90 (`retn 8`) is what MessageBoxWindow's pad
// poll (its vf5 0x9DFBC0) calls per button, 2 for the pad's 0x40 (Confirm); MessageBoxWindow's vftable by RTTI.
// 2V2-FIX (2026-11-10, fix2v2-fix11.i64): 0x9DF830 (`retn 4`, stdcall window) is what the box's button handler (its
// vf14 0x9DF930, `push edx; call` at 0x9DFAA2) calls once it set the answer at +0x54 (0 for the Yes element, 1 else).
// Steam: 0.
// The sound columns (BETA13, 2026-11-19), Community only, static: Hex-Rays (sfxt-re, D:\sfxt-re\tmp\ida-audio2\fixq.exe.i64)
// and objdump disassembly of the same fixq.exe (D:\sfxt-re\tmp\ida-sndcb). The Actor's vftable 0xE34D9C (RTTI) slots
// +0x44/+0x48 hold 0x87B050, 0x87AFE0 (read from the file); each starts `push ebp; mov ebp, esp`, 0x87AFE0 ends `ret 8`
// and 0x87B050 `ret 18h` (it copies the functor to the player's +0x18 with 0x4AD180, then calls the argument's +4 on its
// +0xC). 0x49BE30 (`ret 8`) is what 0x87D9D0's MatchStart/RoundStart/MatchRestart branch calls four times, at
// 0x87DBB8-0x87DBE7 each `push -1/-1/9/0Dh; push ebx; mov ecx, 1/2/5/9; call 49BE30h`: it sets each player's +0x38 to -1. 0x489460
// builds the functor {0xE318C0, release 0x4D4270, clone 0x52DCA0, storage, invoke 0x4987B0} (0x498750: storage
// {fn, adjust, object, adjust}; 0x4987B0 calls fn with ecx = adjust + object). 0x8AB800 (`mov ecx, 8AA010h` /
// `mov ecx, 8AB680h`, `mov edx, esi`) passes the voice callbacks, 0xBA6B90 / 0xBA6E90 the effect ones (0xBA6B50 /
// 0xBA6B30). Steam: 0.
// The voice columns (BETA13, 2026-11-19, fix11.exe.i64 Hex-Rays): 0x8AAFE0 ends `retn 0Ch` (stdcall component, event,
// flag), called by 0x8AB680 (the chain, event = component +0x174) and by Chara::Detail::Coordinator's message handler
// 0x8B9340 (its second vftable, 0xE2F05C) for Match::FirstAttackMessage (event 0). Steam: 0.
// The stub-end columns (BETA13, 2026-11-19, fix11.exe.i64): 0x79DD80 (the player's start) looks the sheet up as
// 0x79EE50(&0x11CAE58, a) -> 0x79E760 (EnterCriticalSection(registry + 40), entry a of the vector at registry +8, 8 bytes
// each), then sheet->[0]->+28 is the CriAtomExAcbHn, whose +0xC object's +276 is the CueTable reader (0x5EE789 ->
// 0x5FEA2D -> 0x6089DB: rows at table +4, row size +16, column count +20 (u16), u16 column offsets at +32, row count
// reader +40; column 6 is Length, big-endian ms, as in the ACB files' CueTable). 0x8AB680's chain part (0x8AB6DC-0x8AB774)
// calls 0x8A9FF0, 0x47CEB0 and 0x4FC680 (`retn 8`) in that order. Steam: 0.
// voiceHumanTest (BETA13, 2026-11-19, fix11.exe.i64 + the exe's bytes): 0x8AA650 (`cdecl(owner shared_ptr*)`, called
// only by 0x8AAFE0 and 0x8AAA00) reads the owner's Request player (0x485FE0: +0x84 vector, 96 B each) +0x1C, the player
// type (0 local human, 1 remote human, 2/3 CPU; BATTLE_INPUT.md), and at 0x8AA6B1 `85 C0 / ... / 0F 94 C3` answers
// type == 0. The other readers of that type (0x8B3650, 0x8BBF00-0x8BCFD0, 0x8D3AD0, 0x8D56C0, 0x8DF1F0) test 2 or 3 only.
// The console colour columns (COLOURS, 2026-11-21), Community only: Hex-Rays and disassembly in a fix11.exe copy
// (F:\sfxt-re\tmp\colours\colours-fix11.i64, dumps in out\sftk\), every byte also read from both 13d70093 and fc1d9604
// (identical at each site). 0x620B0B (`push ebp; mov ebp, esp; mov eax, [ebp+8]`) stores its five arguments and adds
// 64 entries through 0x620A11 (rgba to arg2 +16*i; mode 1 kind 0 and extra4, mode 2 kind 1 and extra3), entries 10-13,
// 22-25, 34-37 and 54-57 all zero; its one caller 0x801281 (in 0x801240, called once from 0x40294F) passes
// 0xFC0310/0xFC0A20/0xFC0E20/0xFC0620/0xFC0318. The table 0xF3EA58 is read only by 0x622C00 (one reference to each
// field in the whole exe): `cmp [ebp-160h], 28h` (imm8 at 0x622D5F), then `mov ax, [eax+0F3EA5Ch]` (0x622D7B), `mov
// ecx, [eax+0F3EA60h]` (0x622DA8), `mov eax, [eax+0F3EA64h]` (0x622DB4), `mov eax, [eax+0F3EA58h]` (0x622DC9).
// Steam: 0 (its sites are matched by pattern only, docs/design/patch/EMBER_PATCH.md).
// The guest columns (GUESTS, 2026-11-22), Community only: the sites the Complete PC Fix's XLiveLessNess module patches
// for the five PS3/Vita characters (research sfxt-ps3chars-2026-11-22.md, F1-F8), Hex-Rays and disassembly in a fix11.exe
// copy (F:\sfxt-re\tmp\ps3chars\ps3-fix11.i64, dumps in out\a1.txt-a3.txt), every original byte read from both
// 13d70093 and fc1d9604 (identical at each site, and what the module checks before it writes). The code table 0xF84CD0
// holds 0xE0BC08 ("UKN") at 19, 45 and 52-54, the exe's code strings sit at the VAs below (each read as the 3 letters
// and a 0). select: 0x9BE42C/474/4B8 are `jnb +5` of the `code == "WHC"|"BLC"|"CMG"` compares in the select roster
// builder 0x9BDA80 (`+0` makes "equal" impossible, so the slot keeps its code), 0x9BECDC/0x9BED01/0x9BED19 the jumps of
// "is selectable" 0x9BEBD0 that return 0 for them (`jnz` -> `jmp`; `jz -44h`/`jz -5Ch` -> `jz +0`). props: the
// factory 0x8C6560 (ActorFactory@Chara vf6) fills its code copy with 0x403DC0 (`lea ecx, [ebp-34h]`, size [ebp-24h],
// capacity [ebp-20h] = 15 before it) right before 0x8C7493, and calls 0x8C2FB0 at 0x8C7679 (`push eax; call`, its
// result in ecx after); 0x8C2FB0 (`__stdcall`) writes the vftable 0xE30B94 (RTTI CDY::UniqueControlComponent, COL at
// -4), the second one at +0x18 and 22 at +0x1C; that vftable's slots 18/30/37 hold 0x8C1F90 (`0x89F2B0(this, a2, 22,
// &E30690, &E30690)`, E30690 = 1,-1,-1,1), 0x89F5A0 and 0x4BF1F0 (read from both files). Mega Man and Pac-Man
// (MGM/PCM, each site's compare names its string, a1.txt): 0x7E0274/0x7E02B9 the `jnb +5` of the skip in const.lua's
// character table reader 0x7E0050; 0x9BE6AD/6F3 the roster builder's blanking; 0x9C06EC/731 the online select's
// random/lock check 0x9C02B0; 0xBAA162/1B8 (`jnz` -> `jmp`) the select info 0xBAA080 that shows them as RYU/KEN;
// 0xB088CA/ACF (`jnz rel32` -> `jmp rel32`, the same target) in 0xB08870; 0xA46BD8 the replay list's PCM. load: the
// factory 0x8C6010's blanking (0x8C6136 `jnz +16h` -> `+0`, 0x8C614B `jz` -> `jmp`), and 0x8BF940's "required" for
// each guest .bac/.bcm/.eff.bac (`jnz` -> `jmp`). menuGun: 0xB08E00 fills [ebp-2Ch] with 0x403DC0 right before
// 0xB091E7 (size [ebp-1Ch], capacity [ebp-18h]) and then compares it with BLR, IBK, PSN, RLN and YOS. Pac-Man's
// model (GUESTS step 4, re-g\g.i64 copy of the db, o1-o17.txt): ActionComponent@Chara vf68 0x8E74E0 calls 0x8E1BA0
// with this + 0x5C0 (ebx there), whose 0x8E1D7F calls 0x773680; Chara PostMain 0x8D6B70 -> 0x8D53D0 runs that vf68
// and then 0x787FF0 (`push edi; mov eax, esi; call 0x787F20`), so each fighter's blend comes right before its own
// bone copy; 0x787F20 pushes ebp, ecx, ebx, esi, edi (the pose: [ebp-10h]), keeps the model in edi and the matrix in
// ebx, and its `jns` at 0x787FA2 skips 0x787FA4..0x787FB2 for a bone the pose maps. The alias list's local array is
// built with 0x4DC140 26 times right before 0xB0AB0F, which pushes its end and begin for the call after 0xB0AB1F.
// cache: 0x78815C (0x7880F0's key match, `jz +37h`), 0xB8D925/9E9/A79 in TextureResource vf0 0xB8D8E0, 0x44DA94
// (0x44DA60's `mov al, 1`, the VS model preload list's "same entry"). Arcade: 0xBD9527/0xBD9571 the imm8 ids that
// 0xBD8C40 maps "MGM"/"PCM" to (`push 1`); 0x7D32E6 `call 0x4685D0` (ret 0Ch) in 0x7D2CD0 with the "JAC_BRY"/"CHR_LEI"
// ranges; 0xB98ADA/0xB98914 the imm32 of `mov edx, 0E0A6ACh` after `mov edx, 0E39100h|0E39110h` ("demo_JAC.emz|gfx")
// in 0xB98A00/0xB98860; the VS music table 0xF7E708 (read by 0xB48560) holds 0xE3E110 "/ui/sound/BGM_VS.acb" at 1 and 2.
constexpr guests::Site kCommunityGuestSelect[] = {
	{0x9BE42C, guests::kWHC, 1, {0x05}, {0x00}},
	{0x9BE474, guests::kBLC, 1, {0x05}, {0x00}},
	{0x9BE4B8, guests::kCMG, 1, {0x05}, {0x00}},
	{0x9BECDC, guests::kWHC, 1, {0x75}, {0xEB}},
	{0x9BED01, guests::kBLC, 1, {0xBC}, {0x00}},
	{0x9BED19, guests::kCMG, 1, {0xA4}, {0x00}},
	{0x7E0274, guests::kMGM, 1, {0x05}, {0x00}},
	{0x7E02B9, guests::kPCM, 1, {0x05}, {0x00}},
	{0x9BE6AD, guests::kMGM, 1, {0x05}, {0x00}},
	{0x9BE6F3, guests::kPCM, 1, {0x05}, {0x00}},
	{0x9C06EC, guests::kMGM, 1, {0x05}, {0x00}},
	{0x9C0731, guests::kPCM, 1, {0x05}, {0x00}},
	{0xBAA162, guests::kMGM, 1, {0x75}, {0xEB}},
	{0xBAA1B8, guests::kPCM, 1, {0x75}, {0xEB}},
	{0xB088CA, guests::kMGM, 6, {0x0F, 0x85, 0xEB, 0x01, 0x00, 0x00}, {0xE9, 0xEC, 0x01, 0x00, 0x00, 0x90}},
	{0xB08ACF, guests::kPCM, 6, {0x0F, 0x85, 0xFC, 0x01, 0x00, 0x00}, {0xE9, 0xFD, 0x01, 0x00, 0x00, 0x90}},
	{0xA46BD8, guests::kPCM, 1, {0x05}, {0x00}},
};
constexpr guests::Site kCommunityGuestLoad[] = {
	{0x8C6136, guests::kMGM, 1, {0x16}, {0x00}},
	{0x8C614B, guests::kPCM, 1, {0x74}, {0xEB}},
	{0x8C0913, guests::kMGM, 1, {0x75}, {0xEB}},
	{0x8C0945, guests::kMGM, 1, {0x75}, {0xEB}},
	{0x8C0977, guests::kMGM, 1, {0x75}, {0xEB}},
	{0x8C0AD8, guests::kPCM, 1, {0x75}, {0xEB}},
	{0x8C0B0A, guests::kPCM, 1, {0x75}, {0xEB}},
	{0x8C0B3C, guests::kPCM, 1, {0x75}, {0xEB}},
};
constexpr guests::Site kCommunityGuestCache[] = {
	{0x78815C, guests::kPCM, 2, {0x74, 0x37}, {0x74, 0x00}},
	{0xB8D925, guests::kPCM, 2, {0x3B, 0xC6}, {0x39, 0xC0}},
	{0xB8D9E9, guests::kPCM, 2, {0x74, 0x2B}, {0xEB, 0x2B}},
	{0xB8DA79, guests::kPCM, 2, {0x75, 0x35}, {0x75, 0x00}},
	{0x44DA94, guests::kPCM, 2, {0xB0, 0x01}, {0xB0, 0x00}},
};
constexpr guests::Site kCommunityGuestStory[] = {
	{0xBD9527, guests::kMGM, 1, {0x01}, {0x0B}},
	{0xBD9571, guests::kPCM, 1, {0x01}, {0x19}},
};
constexpr guests::Sites kCommunityGuests = {
	0xF84CD0, 0xE0BC08, {0xE1EBF0, 0xE1530C, 0xE0D2BC, 0xE0D2C0, 0xE0D2B8}, {19, 45, 52, 53, 54},
	kCommunityGuestSelect, sizeof kCommunityGuestSelect / sizeof *kCommunityGuestSelect,
	{0x8C7493, guests::kAnyGuest, 7, {0xC6, 0x45, 0xFC, 0x1F, 0x8B, 0x75, 0xDC}},
	{0x8C7679, guests::kAnyGuest, 5, {0xE8, 0x32, 0xB9, 0xFF, 0xFF}},
	0x8C2FB0, 0xE30B94, 0x8C1F90, 0x89F2B0, 0x89F5A0, 0x4BF1F0,
	kCommunityGuestLoad, sizeof kCommunityGuestLoad / sizeof *kCommunityGuestLoad,
	{0xB091E7, guests::kMGM, 9, {0x6A, 0x03, 0xC6, 0x45, 0xFC, 0x0D, 0x8B, 0x45, 0xE4}},
	{0x8E1D7F, guests::kPCM, 5, {0xE8, 0xFC, 0x18, 0xE9, 0xFF}},
	{0x787FA4, guests::kPCM, 15, {0xC7, 0x03, 0, 0, 0, 0, 0xC7, 0x43, 0x04, 0, 0, 0, 0, 0xEB, 0x12}},
	{0xB0AB0F, guests::kPCM, 16, {0x8D, 0x94, 0x24, 0x84, 0x06, 0x00, 0x00, 0x52, 0x8D, 0x84, 0x24, 0xD8, 0x00, 0x00, 0x00, 0x50}},
	0x773680, 0x787FC5,
	kCommunityGuestCache, sizeof kCommunityGuestCache / sizeof *kCommunityGuestCache,
	kCommunityGuestStory, sizeof kCommunityGuestStory / sizeof *kCommunityGuestStory,
	{0x7D32E6, guests::kAnyGuest, 5, {0xE8, 0xE5, 0x52, 0xC9, 0xFF}},
	0x4685D0,
	{0xB98ADA, 0xB98914}, 0xE0A6AC,
	{0xF7E70C, 0xF7E710}, 0xE3E110,
};
constexpr OnlineBuild kOnlineBuilds[] = {
	{"Steam", 0x56CB04, 0x56CB09, 0x7FE4F9, 0xE3EFEC, 0x828230, 0x8287F0, 0x827900, 0x11C7814, 0x9FBFD0, 0x9FC83F, 0x9E4C60, 0x7CE650,
	 0x7A5C90, 0, 0, 0, 0, 0x11CD638, 0xE4047C, 0xE4AB44, 0xE3F32C, 0x4168A0, 0x9F7190, 0, 0, 0, 0, 0,
	 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
	 0, 0, 0, 0, 0, 0, 0,
	 0, 0, 0, 0, 0, 0, 0, 0,
	 0, 0, 0, 0, 0, 0, 0, 0,
	 0, 0, 0, 0, 0, 0, 0,
	 nullptr},
	{"Community Fix v1.1", 0x56C654, 0x56C659, 0x7F92F9, 0xE39FBC, 0x823040, 0x823600, 0x822710, 0x11C1614, 0x9F7870, 0x9F80DF,
	 0x9E03A0, 0x7C9A40, 0x7A5420, 0xA84170, 0xE11574, 0x4089B0, 0xAF6960, 0x11C7430, 0xE3B44C, 0xE4599C, 0xE3A2FC, 0x40C6B0, 0x9F2A30, 0xAB1640, 0xAAA3F0, 0xE0F9F8, 0xAB0380, 0xE0F52C,
	 0x11C5FDC, 0xE19DE4, 0xBA7B70, 0xBA7C50, 0x412D90, 0x132E360, 0xE4195C, 0x7BC340, 0xE41D2C, 0xE42294, 0x7BFC60, 0xE41C9C, 0xF84CD0,
	 0x42A400, 0xBAD270, 0xADCB70, 0xAA8F30, 0x9DDA90, 0xE1E3F4, 0x9DF830,
	 0x87B050, 0x87AFE0, 0x49BE30, 0x4987B0, 0x8AB680, 0x8AA010, 0xBA6B30, 0xBA6B50,
	 0x8AAFE0, 0x11CAE58, 0x8A9FF0, 0x47CEB0, 0x4FC680, 0x48, 0x8AA6B1, 0x82309D,
	 0x620B0B, 0xF3EA58, 0x622D5F, 0x622DC9, 0x622D7B, 0x622DA8, 0x622DB4,
	 &kCommunityGuests},
};

} // namespace

const OnlineBuild* FindOnlineBuild(const char* buildName) {
	if (!buildName) return nullptr;
	for (const OnlineBuild& b : kOnlineBuilds)
		if (!strcmp(b.name, buildName)) return &b;
	return nullptr;
}

} // namespace sfxt
