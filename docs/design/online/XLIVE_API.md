# SFxT native online: the Ember xlive.dll API contract

Status: historical. The port dropped the game's own online mode (sessions, sockets, search, QoS, invites, EmberNet): see
`XLIVE_OFFLINE.md` for what xlive.dll answers now. This page keeps the evidence (call sites, layouts, what the game checks).
Was: spec (2026-11-08). Scope: every xlive.dll ordinal SFTK.exe imports, what Ember's
xlive.dll must do with it, and the exact behaviour the game's callers depend on.
Companion to `SFXT_ONLINE.md` (plan) and `TRACE_SPEC.md` (what XLLN saw on a real host).

Evidence base:

- Hex-Rays on the Steam build (`662b50cd`, RTTI names applied, copy `xlapi-steam.i64`).
  Addresses are **Steam** unless written `C:0x...` (**Community Fix v1.1 `fc1d9604`**). Community
  addresses were ported with `tools/port_addresses.py` (masked 48-byte window, one unique hit
  each); all ported functions are listed in section 12.
- The offline stub `sfxt_xlive_compat.dll` (31744 B, b332a5bd, then in the test install's game folder; Ember replaced it in COMPAT, §10b) disassembled
  export by export (capstone). The game folder's `xlive.dll` (37854 B) forwards every
  ordinal to it except 5297, which is `D:\sfxt-re\xlive_bridge.c`: it calls `SfxtSidecar()` and
  returns S_OK.
- XLLN host log `xlln-debug-1.log` (UTF-16, 244,974 lines) for how XLLN answered.

Legend: **F** = forwarded to the compat stub unchanged (until COMPAT, 2026-11-10: there are no F rows any more, §10b). **I** = implement.
**S** = Ember answers it itself with a fixed result (no transport). "Guess" marks anything
not proven by code or log.

---

## 1. Decisions this contract forces

1. **Sign-in is online from boot.** `XUserGetSigninState(0)` must return 2
   (`eXUserSigninState_SignedInToLive`) from the first call, with a stable XUID. The
   sign-in manager polls every frame and compares XUIDs (`0x5CE870`/C:`0x5CE630`). If the
   state or XUID changes mid-run, the game sees a "user changed" bitmask and reacts as if a
   profile signed out. So online-ness cannot be switched on when the player enters the
   lobby.
2. **The save folder follows the online XUID; patch it.** `0x7FE460` (C:`0x7F9260`) names the save
   folder `SXT_SaveData%016I64x`. It uses the XUID from `XUserGetSigninInfo(user, 1 =
   ONLINE_XUID_ONLY)` and falls back to flag 2 (offline XUID) only when that XUID is 0. Under the
   compat stub the online XUID is 0, so today's saves sit under the offline XUID
   `0x1000100010001000`. Reporting a real online XUID would move every player to an empty
   save. **Fix:** the sidecar patches C:`0x7F92F9` (`6A 01` push 1 → `6A 02`; Steam
   `0x7FE4F9`) so the save path always uses the offline XUID. Ember xlive keeps the compat
   stub's offline XUID (`(user+1)*0x10001000` in both dwords).
   The alternative is to return 0 for ONLINE_XUID_ONLY. That is rejected, because the sign-in
   manager stores that XUID as the user identity.
3. **One IN_ADDR per member, used everywhere.** The value returned in `XNADDR.ina` by
   `XNetGetTitleXnAddr` on member M must equal what every other peer gets from
   `XNetXnAddrToInAddr(M's XNADDR)`, from `XSocketGetPeerName`/`recvfrom` on M's packets,
   and must map back with `XNetInAddrToXnAddr`. The game writes its own `XNADDR.ina` into
   ping payloads (port 1002) and matches peers by comparing it with the stored
   peer address (`0x7C5140`). XLLN did the same (instance id `0x00e51b00` everywhere).
4. **Handles.** Sessions, notification listeners and QoS objects carry a tag
   (`0xE3000000 | n`); content handles are kernel objects (§10a). The offline enumerators
   (achievements, marketplace, friends, stats) are refused with the handle -1 (§10b), so
   `XCloseHandle` (5251) refuses any other handle (FALSE) and `XEnumerate` (5256) answers it
   with no items and 18, as the compat stub did. (Until COMPAT both routed foreign handles to it.)
5. **The overlapped functions are generic and Ember's.** 1082/1083/5254 only read the
   `XOVERLAPPED` memory. They work for the offline ordinals' synchronous answers too, because
   the game zero-fills the struct (InternalLow 0 = done).
6. **Ember must replace six compat exports whose stack cleanup is wrong.** These exports
   `ret` with too few bytes for stdcall, so the caller's stack breaks. The online path calls
   four of them: 62 `XNetInAddrToString` (ret 0, needs 0xC), 34 `XWSAFDIsSet` (ret 0, needs 8),
   5309 `XStorageBuildServerPathByXuid` (ret 0, needs 0x20) and 5377 `XUserFindUsers` (ret 0,
   needs 0x1C). 5346 `XUserEstimateRankForRating` (ret 0, needs 0x14) is on the ranked path.
   5266 `XShowMessageBoxUI` (ret 0, needs 0x24) is in error dialogs (guess).
   5376 is also wrong (ret 0, needs 0x18); only offline marketplace code calls it. Since COMPAT
   Ember answers it too (refused, ret 0x18, §10b).
7. **Search results must carry the host's contexts and properties.** The lobby list
   reads them (`0xB49790`): contexts 2..0x10 and 0x800B, properties 0x10000002/3/0x1A/
   0x1B, `X_PROPERTY_GAMER_PUID 0x20008007` (int64) and `X_PROPERTY_GAMER_HOSTNAME
   0x40008109` (wide string). Real LIVE adds the last two by itself, so Ember must add them too.
8. **Keep the sidecar bootstrap in 5297.** Today `XLiveInitializeEx` is how the sidecar
   starts (`xlive_bridge.c`). Ember's 5297 must call `SfxtSidecar()` (or the launcher
   loads it), then answer like compat (return S_OK).
9. **Retire the menu redirect.** `Match.cxx` sends the main menu's online item to the room
   because "the stub xlive fails" sign-in. With Ember xlive signed in online, that hook must be
   off on the native path.

---

## 2. Data layouts (all 32-bit, `#pragma pack` natural)

```c
typedef ULONGLONG XUID;
typedef struct { IN_ADDR ina; IN_ADDR inaOnline; WORD wPortOnline;
                 BYTE abEnet[6]; BYTE abOnline[20]; } XNADDR;          // 36 (0x24)
typedef struct { BYTE ab[8]; }  XNKID;                                  // 8
typedef struct { BYTE ab[16]; } XNKEY;                                  // 16
typedef struct { XNKID sessionID; XNADDR hostAddress; XNKEY keyExchangeKey; } XSESSION_INFO; // 60 (0x3C)
typedef struct { XSESSION_INFO info;                                    // +0x00
                 DWORD dwOpenPublicSlots, dwOpenPrivateSlots;           // +0x3C +0x40
                 DWORD dwFilledPublicSlots, dwFilledPrivateSlots;       // +0x44 +0x48
                 DWORD cProperties, cContexts;                          // +0x4C +0x50
                 XUSER_PROPERTY *pProperties; XUSER_CONTEXT *pContexts; // +0x54 +0x58
               } XSESSION_SEARCHRESULT;                                 // 92 (0x5C)
typedef struct { DWORD dwSearchResults; XSESSION_SEARCHRESULT *pResults; } XSESSION_SEARCHRESULT_HEADER;
typedef struct { DWORD dwContextId; DWORD dwValue; } XUSER_CONTEXT;     // 8
typedef struct { BYTE type; /*pad*/ union { LONG nData; LONGLONG i64Data; double dblData;
                 struct { DWORD cbData; LPWSTR pwszData; } string; float fData;
                 struct { DWORD cbData; BYTE *pbData; } binary; FILETIME ftData; }; } XUSER_DATA; // 16, union at +8
typedef struct { DWORD dwPropertyId; /*pad*/ XUSER_DATA value; } XUSER_PROPERTY;  // 24, type at +8, value at +16
typedef struct { BYTE bFlags, bReserved; WORD cProbesXmit, cProbesRecv, cbData; BYTE *pbData;
                 WORD wRttMinInMsecs, wRttMedInMsecs; DWORD dwUpBitsPerSec, dwDnBitsPerSec; } XNQOSINFO; // 24
typedef struct { UINT cxnqos; UINT cxnqosPending; XNQOSINFO axnqosinfo[1]; } XNQOS;      // 8 + 24n
typedef struct { ULONG_PTR InternalLow, InternalHigh, InternalContext; HANDLE hEvent;
                 void *pCompletionRoutine; DWORD_PTR dwCompletionContext; DWORD dwExtendedError; } XOVERLAPPED; // 28
typedef struct { XUID xuid; DWORD dwInfoFlags; DWORD UserSigninState; DWORD dwGuestNumber;
                 DWORD dwSponsorUserIndex; CHAR szUserName[16]; } XUSER_SIGNIN_INFO; // 40 (0x28)
typedef struct { XUID xuidInvitee, xuidInviter; DWORD dwTitleID; XSESSION_INFO hostInfo;
                 BOOL fFromGameInvite; } XINVITE_INFO;                  // 84
```

The game's own reads confirm these offsets:

- The search buffer stride is 92 (`v12 += 92` in `0x7BE3A0`). The header is `{count, pResults}`.
- The game builds the search parameters with an 8-byte context stride and a 24-byte
  property stride. In `0x7BE6D0`, the property id is at `+5464`, the type byte at `+5472`
  and nData at `+5480`.
- In the QoS read (`0x7BDF50`), bFlags is at XNQOS+8, pbData at +16 and wRttMed at +22.
- `XUserGetSigninInfo` buffers are 40 bytes (`memset(v13,0,40)`, `qmemcpy(..,0x28)`).
- Session code always copies `XSESSION_INFO` as 0x3C bytes. Connect code keeps an `XNADDR`
  (0x24) followed by an `XNKID`, and passes `(xna, xna+36)` to `XNetXnAddrToInAddr`.

**Ember encodings (decision):**

- `XNADDR.ina = inaOnline` = the member's IN_ADDR (decision 3). Pick a unique 32-bit value
  per member, never 0, never `255.255.255.255`, never `127.x`. Example (guess at a good
  range): `10.231.R.M` in network order, where R is a room salt byte and M the member slot.
  `wPortOnline = 0`. `abEnet` and `abOnline` hold the Ember member id, so they map back.
- `XNKID`: 8 random bytes with `ab[0] = 0x80 | (ab[0] & 0x0F)` (the online-peer kind).
  XLLN's was `0x00e51b0000000180`, whose little-endian byte 0 is `0x80`. No game code checks
  the kind bits (guess, nothing found).
- `XNKEY`: 16 random bytes. The game never inspects them. They travel inside `XSESSION_INFO`.
- XUID: `0x0009xxxxxxxxxxxx`. The low 48 bits are a stable hash of the Ember account; the
  0x0009 prefix is the online range, as XLLN's `0x00090000321b3188`. It must be unique per
  player, because members, mute and friend lookups and `XSessionJoinRemote` are all keyed by
  XUID.

---

## 3. XOVERLAPPED completion rules (what the game does)

Every async wrapper in the session layer follows the same pattern. Examples: `0x7B7CD0`
Modify and `0x7B7EA0` Start; the state functions are `0x7B7F20` (C:`0x7B76B0`) and `0x7B7AF0`.

```c
if (ctl->ovActive && ctl->ov.InternalLow == 997) XCancelOverlapped(&ctl->ov);   // 5254
ctl->ovActive = 0; memset(&ctl->ov, 0, 28);
r = XSessionModify(h, flags, pub, priv, &ctl->ov);
ctl->ovActive = 1;
return r == 997 /*ERROR_IO_PENDING*/ || r == 0;
// each frame (0x7B7F20):
if (!ctl->ovActive || ctl->ov.InternalLow != 997) {           // done
    XGetOverlappedExtendedError(&ctl->ov);                     // 1082, value ignored here
    ctl->result = XGetOverlappedResult(&ctl->ov, NULL, FALSE); // 1083 -> ctl+0x68
    op->onComplete(ctl);                                       // queue entry +148
    ...next queued op...
}
```

Rules for Ember:

- An async call either returns 997 with `InternalLow = 997`, or returns 0 with
  `InternalLow = 0`. When it completes, write `InternalHigh` (result/bytes) and
  `dwExtendedError` (HRESULT, 0 on success) first, then write `InternalLow` (Win32 code)
  last with `InterlockedExchange`. The game polls from the main thread. It passes
  `hEvent = 0` and no completion routine, but set the event if one is given.
- Any non-997 `InternalLow` counts as done, so a synchronous answer is fine.
- `XGetOverlappedResult(ov, pdwResult, bWait)`:
  - while pending: return `ERROR_IO_INCOMPLETE` (996), or block if `bWait`;
  - when done: return `InternalLow` and set `*pdwResult = InternalHigh` if non-null.
- The create completion (`0x7B1310`, C:`0x7B0AA0`) fails only when that result is
  **negative** (`result[26] < 0`). It times out after 36 s (0x8CA0).
- `XGetOverlappedExtendedError(ov)` returns `ov->dwExtendedError`, or
  `HRESULT_FROM_WIN32(InternalLow)` when that is 0 and `InternalLow != 0` (guess, GFWL
  behaviour). It returns `HRESULT_FROM_WIN32(ERROR_IO_INCOMPLETE)` while pending.
  - The session finder and the stats/storage readers treat any **nonzero** value as failure
    (`0x7BE3A0`, `0x534A90`, `0x7ACA70`).
  - Successful searches must therefore leave it 0.
- `XCancelOverlapped(ov)`: if pending, abort the op, set `InternalLow = ERROR_CANCELLED`
  (1223) and return 0. Otherwise return 0.
- Two-call buffer protocol (SearchEx 5319, SearchByID 5320, ArbitrationRegister 5333,
  ReadProfileSettings 5331):
  - First call: `pResults = NULL`. Return `ERROR_INSUFFICIENT_BUFFER` (122) synchronously,
    with `*pcb > 0`. The game requires both (`!= 122 || !Size` → abort).
  - The game then allocates `*pcb` bytes, zeroes them and calls again with the overlapped.
  - Size the first answer for the worst case (`dwNumResults` × (92 + property/context
    storage) + 8), because the result set can change between the two calls.

---

## 4. Sign-in and the user

Callers:

- `SignInImplXenon::vf5` `0x5CE250` (C:`0x5CE010`, per frame) and `0x5CE870` (C:`0x5CE630`):
  they compare and refresh the user table.
- `SignInImplXenon::vf16` `0x5CE660` (C:`0x5CE420`): privilege checks.
- `0x804F60` (C:`0x7FFD60`): presence contexts.
- `0x7A7030`: voice.
- `0x7FE460`: save path.
- `0x7B9B10`: the partner/join info.

| Ord | Name | Ember answer | What the game checks |
|---|---|---|---|
| 5262 | `XUserGetSigninState(dwUserIndex)` | **I.** User 0: return 2. Users ≥1: return 0. | `switch`: 0 not signed in, 1 local, 2 Live. For 2 the game calls `XUserGetSigninInfo(u, 1)` and then `(u, 2)`. The compat stub returns 1, which is why online is refused today. |
| 5267 | `XUserGetSigninInfo(u, dwFlags, XUSER_SIGNIN_INFO*)` | **I.** Return 0. Flag 1 (ONLINE_XUID_ONLY): the online XUID. Flag 2 (OFFLINE_XUID_ONLY): `0x1000100010001000` (the compat value). `dwInfoFlags = 1` (LIVE_ENABLED, never GUEST=2), `UserSigninState = 2`, `szUserName` = gamertag. | The game compares the XUID and the `dwInfoFlags & 2` (guest) bit to detect a user change, and copies 40 bytes. The save path uses flag 1 (decision 2). Protected data (`0x5CBFE0`) rejects a blob when `XLiveQueryProtectedDataInformation` reports flag 1 *and* the online XUID is ≠0. The compat 5037 never set that flag, and Ember's 5037 answers flags 0 (§10b, SAVES.md §1a), so saves keep loading. |
| 5261 | `XUserGetXUID(u, XUID*)` | **I.** Return 0 with the online XUID. | Used for identity: the join info (`0x7B9B10`), member is-me tests (`0x7BA620`: compares the member XUID with its own), stats and storage. |
| 5263 | `XUserGetName(u, LPSTR, cch)` | **I.** The Ember display name, ASCII, ≤15 characters, NUL-terminated. Return 0. | `0x7B9B10` passes cch 16. The name goes into the join request (gamertag "sokiee" in the trace). The compat stub returns "Player1". |
| 5265 | `XUserCheckPrivilege(u, XPRIVILEGE, BOOL*)` | **I.** Return 0 and `*pf = TRUE` for 254 (MULTIPLAYER_SESSIONS), 252 (COMMUNICATIONS) and 251 (COMMUNICATIONS_FRIENDS_ONLY). | `vf16(5)` needs 254 TRUE for every signed-in user, or the online entry fails. `0x5CE870` maps 252/251 to the voice level. The compat stub returns `0x4DD` with FALSE. |
| 5277 | `XUserSetContext(u, dwContextId, dwValue)` | **I.** Store per user. Return 0. | It is called before create (`0x7B17A0`: 0x800A, 0x800B, 2..6, 8, 0xC..0x10, 9, 0xA), on QoS open (`0x7AFE00`: 9) and for presence (`0x804F60`: 0x8001). The host's stored values must appear in search results (decision 7). |
| 5276 | `XUserSetProperty(u, dwPropertyId, cbValue, pvValue)` | **I.** Store per user. Return 0. | All calls pass 4-byte values: 0x10000001 version (`atol` of a build string = 444020209 on both builds), 0x10000002 region, 0x10000003 packed bytes, 0x10000019, 0x1000001C. |
| 5260 | `XShowSigninUI` | I (§10b: 0, as the stub) | Only reached when not signed in. |
| 5264 | `XUserAreUsersFriends` | I (BETA3: 0, `*pfResult` TRUE when every XUID is another member of the room; overlapped completes at once) | As a signed-in LIVE user answers; Beta 1/2 answered `0x4DD` (not logged on), as the stub. |
| 5314 | `XUserMuteListQuery` | I (BETA3: 0, `*pfOnMuteList` FALSE written) | Nobody is muted. |
| 5312 | `XFriendsCreateEnumerator` | I (§10b) | Handle −1 and 0, as the stub; XEnumerate(−1) then answers 18. Friend lists are empty. |
| 5315 | `XInviteGetAcceptedInfo(u, XINVITE_INFO*)` | **I** (HOOKS, 2026-11-10; was S): answers the room invite `EmberNet_AcceptRoomInvite` queued (the room host's cached session, §9.1, BUILD_PLAN I6) with 0 until the next accept, the host's SESSION_DEL of that session, or a new seat or link; else `1` as before (`core/Invite.cxx`). | `0x5D0CA0` (C:`0x5D07C0`) needs a return of 0, `dwTitleID == 0x43430FA5` and `hostInfo`. |
| 5331 | `XUserReadProfileSettings` | I (§10b) | Region 0x10040005 reads as 0 under the stub, under XLLN (file missing) and under Ember (the id with a zero int32). Region is then property 0x10000002 = table miss = 0, on every peer. |
| 5377 | `XUserFindUsers` | **I** (Beta 14, replay names): each asked XUID from this PC's own identity, then the room's members (left ones included), then the local name book `names.tsv` in the data folder (`core/NameBook.hxx`, fed by every member with a name, at most 1000, local only); XUID 0 with a name asks the reverse. Reply: +0 the count, +4 a pointer to the found 24-byte `{xuid, name[16]}` entries right after the header (`core/FindUsers.hxx`); `ERROR_INSUFFICIENT_BUFFER` below 8 + 24 n; the overlapped completes at once. Cleans 0x1C (7 args). | The game's XUID -> gamertag cache (C driver `0x7A7AB0`, poll `0x7A7E90`; S `0x7A8320`): replay names in Battle Log and My Collection, gamertag search, ranking. Replays store XUIDs only. The compat stub corrupts the stack. |

---

## 5. Notifications

- `0x56C7D0` (C:`0x56C340`, XLive init): `XLiveInitializeEx`, then
  `XNotifyCreateListener(0xEF)`. The handle is stored and never read. A return of −1 fails
  init with −1.
- `CsSystemImplXenon::vf1` `0x5CC720`: `XNotifyCreateListener(0xA7)` (SYSTEM|LIVE|FRIENDS|
  XMP|PARTY). A return of 0 or −1 fails.
- `0x5CCB80` (C:`0x5CC9D0`) drains the listener every frame:
  `while (XNotifyGetNext(h, 0, &id, &param)) vf22(id, param)`.
- The handler is `vf22` `0x5CC940` (C:`0x5CC790`):

| Id | Meaning | Game reaction |
|---|---|---|
| 0x00000009 | XN_SYS_UI, param BOOL | Sets the global "guide open" byte `0x11C7940` and calls a pause through vf216 (guess). XLLN sent it often. It could let Ember's overlay pause the game (guess). |
| 0x0000000A | XN_SYS_SIGNINCHANGED, param user mask | Re-reads sign-in for those users (flag 0x800 for user 0). |
| 0x0000000B | XN_SYS_STORAGEDEVICESCHANGED | Flag 0x40. |
| 0x00000011 | XN_SYS_MUTELISTCHANGED | Flag 4, which re-queries mute. |
| 0x02000002 | XN_LIVE_INVITE_ACCEPTED, param user | `XInviteGetAcceptedInfo`, then flag 0x20 (the game's own join-from-invite flow). |
| 0x04000002/3 | XN_FRIENDS_FRIEND_ADDED/REMOVED | Flag 8 when the user matches. |
| 0x0E040002 | Party members changed (guess at the name) | Clears `this[14]`. |

`XN_LIVE_CONNECTIONCHANGED` (0x02000001) is not handled. XLLN sent 0x0A and 0x02000001 once
after start (log l.207-208). Nothing in the online flow waits for a notification: sign-in is
polled. Ember sends `0x0A` (param 1) once after the first `XNotifyGetNext`, to mirror XLLN,
and keeps a queue for the invite path.

| Ord | Answer |
|---|---|
| 5270 `XNotifyCreateListener(ULONGLONG qwAreas)` | **I**: a tagged Ember handle with a per-listener queue filtered by area. |
| 651 `XNotifyGetNext(h, dwMsgFilter, DWORD* pdwId, ULONG_PTR* pParam)` | **I**: TRUE and pop, or FALSE. Filter 0 = any. |
| 5251 `XCloseHandle(h)` | **I**: Ember handle → free it (session handles: also Leave/Delete bookkeeping). Otherwise forward. The log shows the game closes `INVALID_HANDLE_VALUE` once at boot (l.189): return FALSE quietly. |

---

## 6. XSession (state machine and every call)

Session controller layout, as used by every wrapper ("ctl"; `Session_XLive` holds one at
`+0xAB8` and a migration copy pointer at `+0xCB8`, `this[686]`/`this[814]`):

| Off | Field |
|---|---|
| +0x00 | state function (`0x7B7F20` waiting, `0x7B7AF0` idle) |
| +0x04 | op queue (deque). Entry: opcode, args (136 B), start fn at +144, done fn at +148. |
| +0x1C | XSession handle (−1 = none) |
| +0x20 | `qwSessionNonce` (8) |
| +0x28 | `XSESSION_INFO` (0x3C) |
| +0x64 | session flags (kept for Modify) |
| +0x68 | last `XGetOverlappedResult` value |
| +0x6C | overlapped active |
| +0x70 | `XOVERLAPPED` |
| +0x94 | arbitration buffer |
| +0x98.. | JoinLocal user indexes / private BOOLs; JoinRemote XUIDs at +0xA0 (8×8) and BOOLs at +0xE0 |

Session flags come from the strategy's vf10 (`0x7B67A0` Game, `0x7B6770` Partner):

- Game, standard: `0x2E | host` → host = **0x2F** = HOST|PRESENCE|STATS|MATCHMAKING|PEER_NETWORK.
  This matches the XLLN log, "flags (0x0000002f)".
- Game, ranked: `0x73E | host` = above | ARBITRATION 0x10 | JOIN_VIA_PRESENCE_DISABLED 0x100 |
  INVITES_DISABLED 0x200 | JOIN_IN_PROGRESS_DISABLED 0x400.
- Partner session (2v2 team-up): `0x2A | host` (no STATS).
- `0x7B0AA0` closes and reopens a room by toggling `0x300` with `XSessionModify`.
  Migration adds `|1` (HOST) in `0x7B1590`.

**Host order** (host log l.698-775 plus code): `XUserSetContext`/`XUserSetProperty` set
(`0x7B17A0`), then the queue runs:

1. Create.
2. JoinLocal(user 0, private TRUE).
3. Modify (0x2F, public 5, private 1).
4. `XNetQosListen` ENABLE|SET_BITSPERSEC and SET_DATA.

Per guest: `XSessionJoinRemote(xuid, private)`.

Per battle, in `0x7B23C0` (C:`0x7B1B50`), a step machine:

1. Ranked only: `XSessionArbitrationRegister`.
2. `XSessionStart(h, 0)`.
3. When it completes, the game sends its `SessionStarted` message.

After a battle: Modify with the same flags, then Start again. The log shows 6 Starts on one
handle, and no End in between.

**Teardown** (`0x7B5250` / `0x7B3D70`): LeaveRemote per member, then End (only if started),
then `XNetQosListen(RELEASE)`, then Delete, then `XCloseHandle`.

**Guest order** (code, not logged):

1. SearchEx (or SearchByID), then QoS lookup.
2. `XSessionCreate(flags 0x2E, slots 2/0, pSessionInfo = the search result's XSESSION_INFO)`
   (`0x7B8A60`).
3. JoinLocal, then the comm connect (`0x7B3320`: XNetXnAddrToInAddr → XNetConnect → TCP
   connect to `ina:1000`).
4. JoinRemote for each other member.

Wrappers accept a return of 0 or 997. Any other return value fails the op.

| Ord | Signature (stdcall) | Ember semantics |
|---|---|---|
| 5300 | `XSessionCreate(dwFlags, dwUserIndex, dwMaxPublic, dwMaxPrivate, ULONGLONG* pqwNonce, XSESSION_INFO* pInfo, XOVERLAPPED*, HANDLE* ph)` | **I.** Write `*ph` and `*pqwNonce` before returning. HOST bit set: make a new XNKID/XNKEY, set `pInfo->hostAddress` = own XNADDR, register the session with the Ember room service (advertise flags, slots, the host's contexts/properties, QoS state). HOST bit clear: `pInfo` is input. Bind the handle to that XNKID (the host is that member). Complete 0. |
| 5327 | `XSessionJoinLocal(h, dwUserCount, const DWORD* pdwUserIndexes, const BOOL* pfPrivate, ov)` | **I.** Add the local XUID. Complete 0. |
| 5326 | `XSessionJoinRemote(h, dwXuidCount, const XUID* pXuids, const BOOL* pfPrivate, ov)` | **I.** Add XUIDs. **Never fail on slot overflow**: the game over-fills private slots (XLLN warned "1 > 1 - 1" and "private (2/1)" and carried on). Complete 0. |
| 5336 | `XSessionLeaveRemote(h, count, const XUID*, ov)` | **I.** Remove. Complete 0 even if a XUID is unknown. |
| 5325 | `XSessionLeaveLocal(h, count, const DWORD*, ov)` | **I.** Same rule. Two callers: one takes the handle from a member record (`0x7B7910`). |
| 5322 | `XSessionModify(h, dwFlags, dwMaxPublic, dwMaxPrivate, ov)` | **I.** Update flags and slots in the advertisement. Hide the session from search when `flags & 0x300` (join via presence or invites disabled), or when it is started and `0x400` is set (guess at LIVE's rule). |
| 5318 | `XSessionStart(h, dwFlags=0, ov)` | **I.** Mark in-game. Complete 0. Repeated Starts without End are legal. |
| 5332 | `XSessionEnd(h, ov)` | **I.** Mark ended. Complete 0. |
| 5330 | `XSessionDelete(h, ov)` | **I.** Remove the advertisement and members. During shutdown (`byte_11C781C`) the game passes `ov = NULL`: complete synchronously and return 0. |
| 5317 | `XSessionWriteStats(h, XUID, dwNumViews, const XSESSION_VIEW_PROPERTIES*, ov)` | **S.** Complete 0. Optionally log the views for Ember stats later. |
| 5319 | `XSessionSearchEx(dwProcIndex, dwUserIndex, dwNumResults, dwNumUsers=1, wNumProps, wNumCtx, XUSER_PROPERTY*, XUSER_CONTEXT*, DWORD* pcb, XSESSION_SEARCHRESULT_HEADER*, ov)` | **I.** Two-call protocol. Results are the room service's open sessions with the same title and version (0x10000001) whose contexts 0x800A (GAME_TYPE), 0x800B (GAME_MODE) and the other contexts/properties passed match exactly. Skip unknown ids (guess: the XLAST queries' 13/10/4 filters are not reproduced). Each result: `info`, slot counts, and the host's contexts and properties **plus 0x20008007 (host XUID, int64) and 0x40008109 (host name, UTF-16)**. Put the strings and arrays inside the caller's buffer after the result array. `dwNumResults` = min(2×n, 25). The game abandons the search after 12 s. |
| 5320 | `XSessionSearchByID(XNKID (by value, 8 B), dwUserIndex, DWORD* pcb, HEADER*, ov)` | **I.** The same, for one XNKID. This path is used for room codes and invites (section 9). |
| 5323 | `XSessionMigrateHost(h, dwUserIndex, XSESSION_INFO* pInfo, ov)` | **I.** `dwUserIndex` = local user: we become host. Make a new XNKID/XNKEY with our XNADDR, write `*pInfo`, and take over the advertisement. The game then sends `pInfo` to the peers in its MigrateRequest (`0x7B4BB0`, C:`0x7B4340`). `dwUserIndex` = 254 (XUSER_INDEX_NONE): `pInfo` is the new host's (input); re-point the handle. Complete 0. |
| 5333 | `XSessionArbitrationRegister(h, dwFlags=0, ULONGLONG qwNonce, DWORD* pcb, XSESSION_REGISTRATION_RESULTS*, ov)` | **S** (ranked only, a later phase). Two-call: return 122 and a size, then complete with every session member as registrant (guess). Until ranked is supported, the Ember UI hides ranked. |
### 6.2 A guest's search in an Ember room waits for the room host (ROOM-BATTLE, 2026-11-10)

FLOW's guest searches once the room host's sidecar says `lobby open` (BUILD_PLAN I8), but that line and the host's
`SESSION_PUT` (I2) travel apart, so the search can come before the record. Test PC run
`D:\sfxt-re\tmp\e2e-runs\20261109-2340-room-battle\r7-testpc-4`, i1: the host's XSessionCreate at `[563897740]`, its
Modify at `[563899083]`, i1's SearchEx at `[563899819]` answered 0 while the other two guests, searching 2.4 s and 5 s
later, found it. The game then shows `ID_DLG_NOB_0003` ("Could not find a lobby to join"), which waits for a press, and
the member never reaches the lobby.

- When this xlive is seated in an Ember room (`Members::Self`), is not the room host (seat 0, I1) and has no SESSION
  record from seat 0 cached, the second SearchEx/SearchByID call does not answer from the cache at once: with an
  overlapped it returns 997 with `InternalLow = 997` and completes (results laid out in the caller's buffer, then
  `InternalLow` last, §3) as soon as a seat-0 record arrives, or after `kRoomHostWaitMs` (10 s, under the game's 12 s
  search timeout) with what the cache has then; without an overlapped it blocks as long. The size call is unchanged
  (122 at once).
- The matching is not loosened: the room host's record still has to pass the GAME_TYPE/GAME_MODE/version filters,
  and a client outside an Ember room (no seat) or the room host itself answers at once as before.
- `XCancelOverlapped` on such a waiting search cancels it for good (review F-NAT-1, 2026-11-10): the game cancels,
  memsets and reissues the same `XOVERLAPPED` (§3), so the waiter must not complete the next op on it or write into a
  buffer the game may reuse. The waiter checks a per-search cancelled flag under the lock it holds while it lays out
  the results and completes the op, so a cancel comes either before (nothing is written; `InternalLow` is 1223 from the
  cancel) or after (the op is already done and the cancel leaves it). A seat change or a link drop does not complete a
  waiting search early: a seat that comes back is when seat 0's record may still arrive.
- Log: `<call>: no session of the room host (seat 0) cached yet: waiting up to 10000 ms for it`, then
  `<call> results <n> after <ms> ms (the room host's session came|none came) -> <ret> (completed)`; every answer of 0
  results says why (`no session cached from the room`, or per cached record: ours, closed, the failing filter, host not
  up); each new cached record logs `room session from seat <s> flags 0x<f> (cached)`. A cancel logs
  `search on overlapped <p> cancelled: its waiter will not complete it`, then `<call>: cancelled after <ms> ms, not
  completed`.

---

## 7. XNet and QoS

| Ord | Signature | Ember semantics / what the game checks |
|---|---|---|
| 51 | `XNetStartup(const XNetStartupParams*)` | **I.** Return 0; anything else aborts boot (`0xBE35D0`, C:`0xBDE9C0`). The game passes `cfgSizeOfStruct=13, cfgFlags=0`, dgram/stream sockets 8/16, buffers 32K/32K, keyReg 8, secReg 32, QoS data 256 B, probe timeout 2 s, 3 retries, 32 responders, pair wait 2 s. |
| 52 | `XNetCleanup()` | **I.** Return 0. |
| 73 | `XNetGetTitleXnAddr(XNADDR*)` | **I.** Fill the XNADDR (section 2). Return `0x66`, which is ETHERNET 2, STATIC 4, GATEWAY 0x20 and DNS 0x40 (guess; add ONLINE 0x80 too). The game only tests for nonzero (`0x7C5AB0`); 0 means PENDING and stalls the comm setup. Called at online bring-up (log l.345) and from `0x7B9B10`. |
| 57 | `XNetXnAddrToInAddr(const XNADDR*, const XNKID*, IN_ADDR*)` | **I.** Look the member up by XNADDR and return its `ina` (decision 3). Nonzero means the connect failed (`0x7C6560`). |
| 60 | `XNetInAddrToXnAddr(IN_ADDR, XNADDR*, XNKID*)` | **I.** The reverse lookup. `pxnkid` is NULL in the game. The host calls it right after `XSocketAccept` and `getpeername` (`0x7C6A40`), so the guest's XNADDR must already be known to the host's xlive when the TCP accept surfaces. |
| 62 | `XNetInAddrToString(IN_ADDR, char*, int cch)` | **I.** Dotted quad, return 0, **stdcall `ret 0xC`** (the compat stub is broken). It is called many times per frame (peer names, logs): keep it allocation-free. |
| 63 | `XNetUnregisterInAddr(IN_ADDR)` | **I.** Drop the security association. Return 0. Mappings stay while the member is in the room. |
| 65 | `XNetConnect(IN_ADDR)` | **I.** Start the Ember link to that member. Return 0; nonzero makes the game unregister and fail. |
| 66 | `XNetGetConnectStatus(IN_ADDR)` | **I.** 0 IDLE, 1 PENDING, 2 CONNECTED, 3 LOST. The game waits for 2 and gives up after 30 s (`0x7C6870`). |
| 75 | `XNetGetEthernetLinkStatus()` | **S.** `0x0B` (ACTIVE\|100MBPS\|FULL_DUPLEX). Only nonzero is tested (`CommSystem_XLive::vf14`, storage). |
| 69 | `XNetQosListen(const XNKID*, const BYTE* pb, UINT cb, DWORD dwBitsPerSec, DWORD dwFlags)` | **I.** Keyed by the session XNKID (ctl+0x28). Flags: ENABLE 1, DISABLE 2, SET_DATA 4, SET_BITSPERSEC 8, RELEASE 0x10. Observed calls: open = `9` with 64000 bps; closed = `2`; data = `4` with 12 bytes `{0, strategy+4, strategy+0x2C}`; Partner/Game = `6` with `{1,0,1}` / `{0,x,y}`; delete = `0x10`. Store `enabled` and `data`; the room service serves them to lookups. |
| 70 | `XNetQosLookup(cxna, const XNADDR* apxna[], const XNKID* apxnkid[], const XNKEY* apxnkey[], cina=0, aina=NULL, adwServiceId=NULL, cProbes=8, dwBitsPerSec=0x8000, dwFlags=0, WSAEVENT=NULL, XNQOS** ppxnqos)` | **I.** `cxna` ≤ 10. Return 0 and allocate an XNQOS with `cxnqos = cxna`, `cxnqosPending = cxna`, then fill entries as answers arrive. For each entry: `bFlags = COMPLETE 1 \| TARGET_CONTACTED 2 \| DATA_RECEIVED 8`, or `\|TARGET_DISABLED 4` when the host's listen is disabled; `pbData`/`cbData` = the host's SET_DATA blob; `wRttMinInMsecs`/`wRttMedInMsecs` = the measured bridge RTT, 0xFFFF if unreachable. The game polls until `cxnqosPending == 0` (`0x7BDF50`). Ping bars: RTT ≤70 → 4, ≤130 → 3, ≤200 → 2, else 1; 0xFFFF → unreachable. On the SearchByID path the game copies `pbData[0..2]` into the entry. |
| 72 | `XNetQosRelease(XNQOS*)` | **I.** Free; return 0. Called for both lookup and service results. |
| 71 | `XNetQosServiceLookup(dwFlags=0, WSAEVENT=NULL, XNQOS**)` | **S.** Fail with `WSAEOPNOTSUPP` and write NULL (there is no LIVE service; FLOW, 2026-11-08). The only caller is `OnlineStateNotifier_XLive`'s start (`0x7A8B30`, C:`0x7A82C0`), which arms its check only when the call returns 0. Its tick (`0x7A8A80`, C:`0x7A8210`) tests the timeout **before** `bFlags & 2`, and ONLINE BATTLE's enter (C:`0xA86A70`) starts the check with timeout 0, so a "contacted" answer still raised `ID_DLG_NET_0303` ("Disconnected from Games for Windows - LIVE.") on the next tick. The earlier rule (return 0 with a static `COMPLETE\|TARGET_CONTACTED` answer) did exactly that. |

XNetRegisterKey, XNetUnregisterKey, XNetCreateKey and XNetXnAddrToMachineId are **not
imported**. Session keys only exist inside `XSESSION_INFO` from 5300 and 5323.

---

## 8. XSockets

Code: the `Comsys::SocketPolicy{VDP,TCP,UDP}` vf0, `Comsys::Socket` vf2..vf16
(`0x7C74F0`..`0x7C7A60`, C:`0x7C6CB0`.. for vf16) and `RecvBuffer*`. Ports: 1000 (VDP battle stream
and the TCP lobby listener), 1001 (UDP, SO_BROADCAST), 1002 (VDP ping). See TRACE_SPEC §2.

| Ord | Signature | Ember semantics |
|---|---|---|
| 1 / 2 | `XWSAStartup(WORD=0x202, WSADATA*)` / `XWSACleanup()` | **I.** Return 0. Also start and stop real Winsock for the bridge pipe. |
| 3 | `XSocketCreate(af=2, type, protocol)` | **I.** VDP = `(2, SOCK_DGRAM 2, 254 IPPROTO_VDP)`, TCP = `(2, 1, 6)`, UDP = `(2, 2, 17)`. Return a virtual handle, or `INVALID_SOCKET` (the game checks −1). |
| 4 | `XSocketClose(s)` | **I.** On TCP, send a FIN/abort to the peer: the peer's recv returns 0 and the game logs "lost connection". |
| 6 | `XSocketIOCTLSocket(s, cmd, u_long*)` | **I.** Only `FIONBIO` (0x8004667E) is used: 1 = non-blocking (always, after create); `Socket::vf13` can set it back to blocking. Support FIONREAD too (cheap). |
| 7 | `XSocketSetSockOpt(s, level, opt, const char*, len)` | **I.** Accept TCP_NODELAY (6/1) and SO_BROADCAST (0xFFFF/0x20). Return 0. |
| 11 | `XSocketBind(s, const sockaddr_in*, 16)` | **I.** The address is INADDR_ANY or own; the port is 1000/1001/1002. Bind (port, protocol) for this member. |
| 13 | `XSocketListen(s, 16)` | **I.** |
| 14 | `XSocketAccept(s, sockaddr_in*, int* len=16)` | **I.** Return the connected socket, or −1 with WSAEWOULDBLOCK. Peer address = (guest ina, guest's ephemeral port). The log shows port 54851; any nonzero port works. |
| 12 | `XSocketConnect(s, const sockaddr_in*, 16)` | **I.** Non-blocking: return −1 with **WSAEWOULDBLOCK (10035)**. The socket becomes writable once connected (`Socket::vf15` polls `select` on write+except). On failure, put it in the except set. |
| 10 | `XSocketGetPeerName(s, sockaddr_in*, int*)` | **I.** `{AF_INET, port, ina}`. The host calls it twice after accept. |
| 15 | `XSocketSelect(nfds, fd_set* r, fd_set* w, fd_set* e, const timeval*)` | **I.** The game always passes one socket and a zero timeout (`vf16`: read+except; `vf15`: write+except). Readable: data queued, a pending accept, or a TCP close. Writable: TCP connected. Except: connect failed. Return the ready count. |
| 34 | `XWSAFDIsSet(SOCKET, fd_set*)` | **I.** `__WSAFDIsSet` semantics, **stdcall `ret 8`** (the compat stub is broken). |
| 24 / 20 | `XSocketSendTo(s, buf, len, flags, to, tolen)` / `XSocketRecvFrom(s, buf, len, flags, from, fromlen)` | **I.** Datagrams to and from `(ina, port)`. VDP payloads start with the game's own u16 game-data length (`SendBufferVDP`/`RecvBufferVDP` add it); pass the bytes through unchanged. An empty queue: −1 with WSAEWOULDBLOCK (the game maps that to "0 bytes"). Volume: about 60 packets/s per peer in battle. The UDP 1001 broadcast to `255.255.255.255` (`Peer_XLive::vf0_o4` when no XNADDR is known) may go to all members or be dropped (no traffic was seen; guess: drop). |
| 22 / 18 | `XSocketSend` / `XSocketRecv` | **I.** A TCP byte stream (reliable, ordered: one QUIC stream per member pair). Recv returns 0 only on a peer close; WSAEWOULDBLOCK when empty. |
| 27 | `XSocketWSAGetLastError()` | **I.** Per-thread last error from the functions above. The compat stub always returns 10050 (WSAENETDOWN). |
| 38 / 40 | `XSocketNTOHS` / `XSocketHTONS` | **I** (since COMPAT): the byte swap, `ret 4`, as the stub (§10b). |

`XSocketGetSockOpt` (8) is **not** imported by SFTK.exe. The trailing lines 114-119 of
`xlive-ordinals.txt` (6, 2, 8, 2, 3, 4) look like a second module's import list (guess).

---

## 9. Joining by Ember room code

Two native entry points exist. Both are unproven end to end.

1. **Search by ID.** Ember's room code resolves to the host's XNKID. The finder's
   `SessionFinder_XLive::vf1` (`0x7BEA08` → `0x7BE570`, C:`0x7BDD10`) calls
   `XSessionSearchByID`, then QoS, then the normal join. This needs a way to make the game run
   vf1 with our XNKID. The likely route is the invite flow below.
2. **Invite accepted.** Queue `XN_LIVE_INVITE_ACCEPTED` (param 0). `XInviteGetAcceptedInfo`
   returns an `XINVITE_INFO` with `dwTitleID 0x43430FA5`, `fFromGameInvite TRUE` and
   `hostInfo` = the host's XSESSION_INFO. The game sets `CsSystem flag 0x20` and its
   `InvitationProcManagerXenon` takes over. This is the recommended way to join from the
   Ember UI, to verify in milestone 1.

### 9.1 The room host's invite (HOOKS, 2026-11-10; static only, not run yet)

A guest seated in an Ember room enters the room host's Endless lobby through the game's own invite path
(`D:\sfxt-re\docs\LOBBY_HOOKS.md` §2, H5). The sidecar calls `EmberNet_AcceptRoomInvite` (BUILD_PLAN I6) once the room
host said `lobby open` (I8), from its pad hook:

- xlive takes the newest SESSION record cached from seat 0 (an open one before a `0x300`-closed one) and keeps an
  `XINVITE_INFO`: `xuidInvitee` = own XUID, `xuidInviter` = seat 0's XUID, `dwTitleID` = 0x43430FA5,
  `hostInfo` = {the record's XNKID, seat 0's XNADDR from the room (as a search result has it), the record's XNKEY},
  `fFromGameInvite` TRUE. It posts `XN_LIVE_INVITE_ACCEPTED` (0x02000002, param 0) to every listener whose areas take
  LIVE (the game's per-frame 0xA7 one included). Answer 1; 0 when no record of seat 0 is cached or seat 0 is not up
  (the sidecar asks again every 500 ms, at most 15 s); -1 without a seat or on the room host.
- 5315 `XInviteGetAcceptedInfo(0, ...)` answers that invite with 0 (any number of times) until the next accept, the
  host's SESSION_DEL of that session, or a new seat or link; any other user, or no invite: 1, as before.
- The game (C, LOBBY_HOOKS §2): the notify handler 0x5CC790 reads it through 0x5D07C0, App_InviteAccepted 0xB36320
  closes the shown dialog and launches `Invitation`, whose chain searches the invited session (0x7ABAC0; SearchByID is
  answered from the same cache, §6), joins it (Game_XLive vf3) and Transits by its criteria to `EndlessBattle`.
- Log: `EmberNet: room invite: seat 0's session <xnkid> flags 0x<f> inviter 0x<xuid>: XN_LIVE_INVITE_ACCEPTED posted`
  (or why not), and `XInviteGetAcceptedInfo 0 session <xnkid> inviter 0x<xuid> title 0x43430fa5 -> 0`.

---

## 10. Everything else: classification of all 113 imports

| Ord | Name | Class | Note |
|---|---|---|---|
| 5305 | XStorageUploadFromMemory | S | Complete 0 (nothing stored). |
| 5311 | XOnlineCleanup | I | Stop the Ember online client. Return 0. |
| 51 | XNetStartup | I | §7 |
| 5331 | XUserReadProfileSettings | I | §4 |
| 62 | XNetInAddrToString | I | §7, the compat stub's stack cleanup is wrong |
| 5309 | XStorageBuildServerPathByXuid | S | Write `L"ember:/<xuid>/<file>"` and the length, return 0, **ret 0x20** (the compat stub's cleanup is wrong). |
| 52 | XNetCleanup | I | |
| 1 | XWSAStartup | I | |
| 71 | XNetQosServiceLookup | S | §7 |
| 5377 | XUserFindUsers | I | §4 (Beta 14: names from the room and the name book), the compat stub's stack cleanup is wrong |
| 5003 | XLiveUninitialize | I | |
| 5030 | XLivePreTranslateMessage | I | |
| 5297 | XLiveInitializeEx | I | Start the sidecar (decision 8), return S_OK. |
| 5270 | XNotifyCreateListener | I | §5 |
| 5002 | XLiveRender | I | |
| 5007 | XLiveOnResetDevice | I | |
| 5038 | XLiveCloseProtectedDataContext | I | |
| 5037 | XLiveQueryProtectedDataInformation | I | It must keep reporting no flags (§4, 5267, §10b). |
| 5035 | XLiveUnprotectData | I | |
| 5036 | XLiveCreateProtectedDataContext | I | |
| 5034 | XLiveProtectData | I | |
| 5252 | XShowGamerCardUI | I | |
| 651 | XNotifyGetNext | I | §5 |
| 5376 | XMarketplaceCreateOfferEnumeratorByOffering | I | The compat cleanup was wrong (ret 0, needs 0x18); Ember refuses it (1) and pops 0x18 (§10b). |
| 5365 | XShowMarketplaceUI | I | |
| 5372 | XMarketplaceCreateOfferEnumerator | I | |
| 5367 | XContentGetMarketplaceCounts | I | |
| 5260 | XShowSigninUI | I | |
| 5265 | XUserCheckPrivilege | I | §4 |
| 5360 | XLiveContentCreateEnumerator | I | §10a (AUDIO). The compat stub returned 1, which the DLC loader shows as ID_DLG_DLC_0001. |
| 5349 | XLiveProtectedVerifyFile | I | §10a: S_OK, the answer the loader needs (as the stub, §10b). |
| 5350 | XLiveContentCreateAccessHandle | I | §10a (AUDIO) |
| 5355 | XLiveContentGetPath | I | §10a (AUDIO) |
| 5216 | XShowKeyboardUI | I | |
| 5275 | XShowFriendsUI | I | |
| 5206 | XShowMessagesUI | I | |
| 5315 | XInviteGetAcceptedInfo | I (HOOKS, 2026-11-10; was S) | §9 |
| 5278 | XUserWriteAchievements | I | |
| 5280 | XUserCreateAchievementEnumerator | I | |
| 5345 | XStorageDownloadToMemory | S | Complete with `dwExtendedError = 0x8015C004` (XONLINE_E_STORAGE_FILE_NOT_FOUND) and `InternalLow = ERROR_FUNCTION_FAILED`. The game expects that value (`0x7ACA70` checks `== 0x8015C004`, C 0x7AC200 too; any other error aborts the invite join with ID_DLG_NOB_0005, LOBBY_HOOKS §9); XLLN failed the same way (sftk.xoc and validation.dat missing, log l.354/670) and online worked. |
| 5317 | XSessionWriteStats | S | §6 |
| 5281 | XUserReadStats | I | Leaderboards stay empty. |
| 2 | XWSACleanup | I | |
| 5256 | XEnumerate | I | Content enumerators (5360) are Ember's; any other handle (an offline enumerator's −1) gets no items and 18 (§10b). |
| 5286 | XUserCreateStatsEnumeratorByXuid | I | |
| 5312 | XFriendsCreateEnumerator | I | |
| 5276 | XUserSetProperty | I | §4 |
| 5346 | XUserEstimateRankForRating | S | Complete with `dwExtendedError = E_FAIL`, **ret 0x14** (ranked; the compat stub's cleanup is wrong). |
| 5330 | XSessionDelete | I | §6 |
| 5326 | XSessionJoinRemote | I | §6 |
| 5251 | XCloseHandle | I | §5; a foreign handle is refused (§10b). |
| 1083 | XGetOverlappedResult | I | §3 |
| 5318 | XSessionStart | I | §6 |
| 5325 | XSessionLeaveLocal | I | §6 |
| 5336 | XSessionLeaveRemote | I | §6 |
| 5332 | XSessionEnd | I | §6 |
| 5322 | XSessionModify | I | §6 |
| 5333 | XSessionArbitrationRegister | S | §6, ranked |
| 5323 | XSessionMigrateHost | I | §6 |
| 5300 | XSessionCreate | I | §6 |
| 5327 | XSessionJoinLocal | I | §6 |
| 69 | XNetQosListen | I | §7 |
| 5263 | XUserGetName | I | §4 |
| 5314 | XUserMuteListQuery | I | |
| 5264 | XUserAreUsersFriends | I | |
| 5320 | XSessionSearchByID | I | §6 |
| 5254 | XCancelOverlapped | I | §3 |
| 1082 | XGetOverlappedExtendedError | I | §3 |
| 70 | XNetQosLookup | I | §7 |
| 72 | XNetQosRelease | I | §7 |
| 5319 | XSessionSearchEx | I | §6 |
| 5261 | XUserGetXUID | I | §4 |
| 75 | XNetGetEthernetLinkStatus | S | §7 |
| 63 | XNetUnregisterInAddr | I | §7 |
| 66 | XNetGetConnectStatus | I | §7 |
| 73 | XNetGetTitleXnAddr | I | §7 |
| 57 | XNetXnAddrToInAddr | I | §7 |
| 65 | XNetConnect | I | §7 |
| 60 | XNetInAddrToXnAddr | I | §7 |
| 7 | XSocketSetSockOpt | I | §8 |
| 3 | XSocketCreate | I | §8 |
| 14 | XSocketAccept | I | §8 |
| 4 | XSocketClose | I | §8 |
| 10 | XSocketGetPeerName | I | §8 |
| 11 | XSocketBind | I | §8 |
| 6 | XSocketIOCTLSocket | I | §8 |
| 22 | XSocketSend | I | §8 |
| 27 | XSocketWSAGetLastError | I | §8 |
| 13 | XSocketListen | I | §8 |
| 20 | XSocketRecvFrom | I | §8 |
| 18 | XSocketRecv | I | §8 |
| 15 | XSocketSelect | I | §8 |
| 24 | XSocketSendTo | I | §8 |
| 12 | XSocketConnect | I | §8 |
| 34 | XWSAFDIsSet | I | §8, the compat stub's stack cleanup is wrong |
| 38 | XSocketNTOHS | I | |
| 40 | XSocketHTONS | I | |
| 5020 | XLivePBufferGetDWORD | I | |
| 5021 | XLivePBufferSetDWORD | I | |
| 5019 | XLivePBufferSetByte | I | |
| 5018 | XLivePBufferGetByte | I | |
| 5017 | XLivePBufferFree | I | |
| 5294 | XLivePBufferGetByteArray | I | |
| 5295 | XLivePBufferSetByteArray | I | |
| 5016 | XLivePBufferAllocate | I | |
| 5008 | XHVCreateEngine | I | −1 with `*ppEngine = 0`, as the stub (§10b). `0x7A7840` (C:`0x7A6FD0`) then returns 0, and `0x7A7030` checks the engine pointer before every use, so voice is just off (guess: safe; XLLN created an engine). |
| 5310 | XOnlineStartup | I | Start the Ember online client (the bridge pipe). Return 0. |
| 5267 | XUserGetSigninInfo | I | §4 |
| 5277 | XUserSetContext | I | §4 |
| 5262 | XUserGetSigninState | I | §4 |
| 5215 | XShowGuideUI | I | |
| 5266 | XShowMessageBoxUI | S | Return `ERROR_FUNCTION_FAILED` with **ret 0x24**. Caller `0xA64BB0` (guess: an error dialog that could appear online). |
| 5284 | XUserCreateStatsEnumeratorByRank | I | |

Totals: **F 44** (one of them, XEnumerate, routed by handle), **I 58** (XCloseHandle
routed), **S 11** (5315 counted as S here; it became I with HOOKS, 2026-11-10). 113 in all.

Since AUDIO (2026-11-09): **F 41**, **I 61**, **S 11**. The three content ordinals moved from F to I (§10a), so the .def
had 40 forwarders (XEnumerate was routed in code).

Since COMPAT (2026-11-10): **F 0**, **I 102**, **S 11**. Ember's xlive.dll answers every ordinal itself (§10b); the .def
has no forwarder and the DLL loads no other xlive.

## 10a. Content packages (package AUDIO)

The GFWL exe's DLC loader (`CsSys::DownloadContentsWin32`, Community vtable `0xE4AE78`: start `0x5CED00`, update
`0x5CEEA0`; Hex-Rays on `fix11.i64`) mounts the licence packs that unlock every DLC character, costume and colour. It
calls, in order:

1. `XUserGetSigninInfo(user, 1)`. An online XUID of 0 ends it with no content and no dialog (the compat stub's way).
   Ember's online XUID is never 0, so the rest must be answered.
2. `XLiveContentCreateEnumerator(32, info, &cb, &h)`, where `info` is version 1, mask 2, the user, and content type 2
   at `+0x1C` (0x38 bytes). 18 (`ERROR_NO_MORE_FILES`) means no packs, which is fine. Any other failure shows
   `ID_DLG_DLC_0001` "Your downloadable content could not be loaded properly" (FAST_BOOT_CHECK.md). The compat stub
   returned 1.
3. `XEnumerate(h, buf[0x400], cb, NULL, &ov)` must return 997, then `XGetOverlappedResult(&ov, &n, TRUE)` and the
   32-byte `XLIVE_CONTENT_INFO` items (version, title, type, 20-byte content ID). An item with title 0 ends the list.
   The loader closes `h` with Win32 `CloseHandle` (`0x5CEE5B`), so `h` is a kernel object.
4. Per item: `XLivePBufferAllocate(28)` (Ember's since COMPAT, §10b); `XLiveContentCreateAccessHandle(user, item, 1, buf, 0, &a, NULL)`
   must be 0; `XLivePBufferGetDWORD(buf, 0x18)` is the licence mask (`0x5CEFE5`); `XLiveContentGetPath(user, item,
   path, &cch)` with `cch = 0x104`; `XLiveProtectedVerifyFile(a, 0, file)` on every file of `<path>\Content\` and on
   `content.xbx` (S_OK). Then `<path>\Content\` is mounted and its `dlc_dat_*.cfg` read. `a` is closed with
   `XCloseHandle`.

Ember answers from the player's own install, as XLLN did. Every folder of `<game>\XLiveLessNess\dlc\43430FA5\` with a
`content.xbx` (UTF-16 INI, `[All]`: `ContentID`, `ContentPackageType`, `OfferingID`) is a package; the Community Fix
v1.1 install has ten (`Pack_000-099` ... `Pack_900-999`). The licence mask is `0xFFFFFFFF` (XLLN's log: "license mask
0xffffffff (no .LIC file, default)"). It goes into the game's protected buffer, every dword of the 28 (Ember's own
buffer since COMPAT; until then the compat stub's, through its `XLivePBufferSetDWORD`).

A test copy of the install needs its `XLiveLessNess` folder (a junction). Without it the game loads no DLC and shows no
dialog. `xlive.log` lists the packages and each call (`content: ...`, `XLiveContentCreateEnumerator ...`,
`XEnumerate content ...`, `XLiveContentCreateAccessHandle ...`, `XLiveContentGetPath ...`). On the first boot with the
packs, the main menu shows a few `ID_DLG_UNL_*` notices (content just unlocked), once each.

---

## 10b. The offline ordinals, and parity with the compat stub (package COMPAT, 2026-11-10)

Until COMPAT, 40 ordinals were `.def` forwarders to `sfxt_xlive_compat.dll` (b332a5bd), which only the test install had,
so the launcher kept the game's own xlive.dll (XLiveLessNess) on every player's PC (BUILD_PLAN D23, U14). Now Ember's
xlive.dll answers all 114 itself: `src/xlive/core/ApiProfile.cxx` (protected buffers, `PBuffer.*`; protected data;
profile settings) and `ApiOffline.cxx` (`Offline.hxx`: the LIVE services and the guide).

**Rule.** Ember answers as the stub did, return value and writes, because every test run before COMPAT was made with
those answers, except where the stub was wrong in a way no caller can rely on. Evidence: the stub's export table and
each export disassembled for its return value and writes (capstone; nothing copied), every call site in the Community
build (Hex-Rays on a copy of `fix11.i64`, C addresses below), and XLLN's `xlive.dll.xlln-original` for the protected
data (it copies too). `SfxtXliveCompatDiff` (DEV only, `tests/xlive/compat_diff_test.cxx`) runs both DLLs with the game's
arguments and checks each verdict: **same** (every result, byte and stack drift equal), **same for the game** (only what
the game's caller reads is equal) or **fixed** (the game sees the difference: a stub bug not copied).

The stub exports exactly the game's 113 imports (not ordinal 8, D22) and imports nothing but the CRT and a few kernel32
calls: it reads and writes no file, so there is nothing besides buffers to compare.

### The 40 ordinals COMPAT took over

| Ord | Name | Game caller (C) | Stub | Ember | Verdict |
|---|---|---|---|---|---|
| 38 / 40 | XSocketNTOHS / XSocketHTONS | socket policies 0xAF8E80.., 0xAF9560.., 0x7C4180 | byte swap | byte swap | same |
| 5002 | XLiveRender | 0x576D80, every frame | 0 | 0 | same |
| 5003 | XLiveUninitialize | 0x56C7D0, at exit | 0 | 0 (a line) | same |
| 5007 | XLiveOnResetDevice | 0x57BF10 | 0 | 0 | same |
| 5008 | XHVCreateEngine | 0x7A6FD0 (`< 0`: voice off) | −1, `*ppEngine = 0` | the same | same |
| 5016 | XLivePBufferAllocate | DLC flags 0x7DCF00, 0x7DD340, 0x7DD620, 0x7DDD10; licence 0x5CEF89 | malloc'd, tag 0xDEADBEEF, bytes **uninitialised** | the same header, bytes **zeroed** | same (every buffer is written in full before it is read) |
| 5017 | XLivePBufferFree | the flag destructors, the loader | frees a tagged buffer, 0 | the same | same |
| 5018 / 5019 | XLivePBufferGetByte / SetByte | 0x7DC5D0, 0x7DC6C0, 0x7DC710.., 0x965A30, 0x96A170, 0x971F30 | 0 always; bound `offset <= size` (one byte past) | 0 always; bound `offset < size` | same for every in-range call (the game makes no other) |
| 5020 / 5021 | XLivePBufferGetDWORD / SetDWORD | 0x7DCC90, 0x7DCD50; the licence read 0x5CEFE5 (result checked) | 0 always; bound `offset <= size - 4` (wraps for size < 4) | 0 always; bounded correctly | same |
| 5294 / 5295 | XLivePBufferGetByteArray / SetByteArray | 0x7DC620, 0x7DD2B0, 0x7DD910, 0x9753B0 | 0 always; copy if in range | the same | same |
| 5030 | XLivePreTranslateMessage | 0x56C870, every message | FALSE | FALSE | same |
| 5034 | XLiveProtectData | the save envelope 0x5CBDE0 | `*pcb = size`; copies without checking `*pcb`; S_OK | `*pcb = size`; copies only into a buffer that fits; the size question answers HRESULT_FROM_WIN32(122) (as XLLN) | same for the game (it ignores the question's result) |
| 5035 | XLiveUnprotectData | the save envelope 0x5CBEE0 (needs 4 back) | E_FAIL without both out pointers; `*phContext = 1`; size cut to 12; the question answers a bare 122 | the same, but the whole size, and HRESULT_FROM_WIN32(122) | same for the game (4 is 4; anything else is refused by both) |
| 5036 | XLiveCreateProtectedDataContext | 0x5CBDE0 | context 1, 0 | the same | same |
| 5037 | XLiveQueryProtectedDataInformation | 0x5CBEE0 (flag 1 + online XUID rejects the save) | 0, writes nothing | 0, flags 0 | same (the loader zeroes the flags first) |
| 5038 | XLiveCloseProtectedDataContext | both | 0 | 0 | same |
| 5349 | XLiveProtectedVerifyFile | the DLC loader 0x5CEEA0 | 0 | 0 | same |
| 5206 / 5215 / 5275 | XShowMessagesUI / XShowGuideUI / XShowFriendsUI | 0x5D07A0 / 0xB33880 / 0x5D0770 | 1 / 1 / 0 | the same | same |
| 5216 | XShowKeyboardUI | 0x5D0550 (wants 997) | 0, nothing written | the same | same |
| 5252 | XShowGamerCardUI | 0x5CC6E0 | 0 | 0 | same |
| 5260 | XShowSigninUI | 0x5CDEE0 (not signed in only) | 0 | 0 | same |
| 5264 | XUserAreUsersFriends | 0x537640, 0x7B9DB0, 0x7BA250 (start from FALSE) | 0x4DD, nothing written | 0, room members TRUE (BETA3) | fixed |
| 5278 | XUserWriteAchievements | 0x5D0C00, every frame while some are queued | 0, XOVERLAPPED untouched | the same (one log line) | same |
| 5280 | XUserCreateAchievementEnumerator | 0x5D0F40, 0x5D1060 ("fail!", then XCloseHandle(−1)) | 1, `*pcb = 0`, handle −1 | the same | same |
| 5281 | XUserReadStats | 0x7AD500 (wants 122) | 0, `*pcb = 4`, `dwNumViews = 0` | the same | same |
| 5284 | XUserCreateStatsEnumeratorByRank | 0x7AD720 | 1, `*pcb = 0`, handle −1 | the same | same |
| 5286 | XUserCreateStatsEnumeratorByXuid | 0x7AD5C0 | 1, handle −1 (`*pcb` untouched) | the same | same |
| 5312 | XFriendsCreateEnumerator | 0x7AE7C0 (then XEnumerate, wants 997) | 0, handle −1 | the same | same |
| 5314 | XUserMuteListQuery | 0x536B80, 0x537530 (start from FALSE) | 0, nothing written | 0, FALSE written | same for the game |
| 5331 | XUserReadProfileSettings | the region 0x7A86E0: size, then nData at `pSettings + 32` | 122 and 0x800 when `*pcb < 0x800`; then 2040 zeroed "settings" | 122 and `8 + 40n`; then the n ids asked, each XSOURCE_DEFAULT with a zero of its type | same for the game (the region reads 0) |
| 5365 / 5367 / 5372 | XShowMarketplaceUI / XContentGetMarketplaceCounts / XMarketplaceCreateOfferEnumerator | the offline DLC store 0x9E2FD0, 0x5CD120 (wants 997), 0x5CD010 | 1 | 1 | same |
| 5376 | XMarketplaceCreateOfferEnumeratorByOffering | 0x5CD080, 0x5CD400 | 0, no handle written, **`ret 0`** (6 arguments left on the stack) | 1, `ret 0x18` | **fixed** (the store's failure path, state 3, instead of a broken stack) |
| 5251 (foreign) | XCloseHandle(−1) | boot 0x56C7D0; 0x5D0F40 | FALSE | FALSE | same |
| 5256 (foreign) | XEnumerate(−1) | 0x7AE7C0, 0x5D0F40 | 18, `*pcItems = 0` | the same | same |

### The other 73: Ember's online answers (and where the stub was broken)

These were Ember's before COMPAT and are unchanged; they differ from the stub by design (the stub is an offline,
signed-out xlive), and the differential test does not call them. The stub's answers, for the record:

| Ord | Stub | Ember |
|---|---|---|
| 1 XWSAStartup | `wVersion = 2`, 0 | §8 |
| 2 XWSACleanup | returns what EAX held | §8 |
| 3, 11, 14 XSocketCreate / Bind / Accept | −1 | §8 |
| 4, 6, 7, 12, 13, 15, 18, 20, 22, 24 (other XSocket*) | 0 | §8 |
| 8 XSocketGetSockOpt | not exported (D22) | §8 |
| 10 XSocketGetPeerName | zeroes a 16-byte name, 0 | §8 |
| 27 XSocketWSAGetLastError | 10050 (WSAENETDOWN) | §8 |
| 34 XWSAFDIsSet | 0, **`ret 0`** (needs 8) | §8, `ret 8` |
| 51, 52, 63, 65, 66, 69, 70, 71, 72 (XNet, QoS) | 0 | §7 |
| 57 XNetXnAddrToInAddr | `*pina = 0`, 0 | §7 |
| 60 XNetInAddrToXnAddr | 0, nothing written | §7 |
| 62 XNetInAddrToString | 0, **`ret 0`** (needs 0xC) | §7, `ret 0xC` |
| 73 XNetGetTitleXnAddr | `ina = 127.0.0.1`, 4 (static) | §7 |
| 75 XNetGetEthernetLinkStatus | 1 | §7 |
| 651 XNotifyGetNext | FALSE | §5 |
| 1082, 1083, 5254 (overlapped) | 0 (1083: `*pdwResult = 0`) | §3 |
| 5261 XUserGetXUID | 0x1000100010001000 | §4 (the online XUID) |
| 5262 XUserGetSigninState | 1 (locally) | §4 (2, LIVE) |
| 5263 XUserGetName | "Player1" (1 when `cch < 8`) | §4 |
| 5265 XUserCheckPrivilege | 0x4DD, FALSE | §4 |
| 5266 XShowMessageBoxUI | 0, **`ret 0`** (needs 0x24) | §10, `ret 0x24` |
| 5267 XUserGetSigninInfo | flag 1: XUID 0; else `(user+1) * 0x10001000`, flags 1, state 1 | §4 (flag 2 gives the same offline XUID, so the save folder is the same) |
| 5270 XNotifyCreateListener | handle 1 | §5 |
| 5276, 5277 XUserSetProperty / SetContext | 0 | §4 |
| 5297 XLiveInitializeEx | 0 | §10 |
| 5300 XSessionCreate | −1 | §6 |
| 5305, 5317, 5318, 5319, 5322, 5323, 5325, 5326, 5327, 5330, 5332, 5333, 5336, 5345 | 0 | §6, §10 |
| 5309 XStorageBuildServerPathByXuid | 0, **`ret 0`** (needs 0x20) | §10, `ret 0x20` |
| 5310, 5311 XOnlineStartup / Cleanup | 0 | §10 |
| 5315 XInviteGetAcceptedInfo | 1 | §9 |
| 5320 XSessionSearchByID | `*pcb = 0`, 0 | §6 |
| 5346 XUserEstimateRankForRating | 0, **`ret 0`** (needs 0x14) | §10, `ret 0x14` |
| 5350 XLiveContentCreateAccessHandle | handle −1, E_OUTOFMEMORY | §10a |
| 5355 XLiveContentGetPath | empty path, `*pcch = 0`, 0 | §10a |
| 5360 XLiveContentCreateEnumerator | handle −1, 1 (ID_DLG_DLC_0001) | §10a |
| 5377 XUserFindUsers | 0, **`ret 0`** (needs 0x1C) | §4, `ret 0x1C` |

So nothing the stub did is missing: the 40 are answered as it answered them (two fixed), and the 73 are Ember's online
answers, the seven broken stack cleanups (34, 62, 5266, 5309, 5346, 5377 and now 5376) included.
---

## 11. How XLLN answered (for comparison)

From the host log (TRACE_SPEC §1-2 and the lines cited):

- **Identity.** `XNADDR.ina` = instance id `0x00e51b00` (not a real IP). `portBaseHBO 0`
  (l.345). The same value served as IN_ADDR in pings and connects. XUID `0x00090000321b3188`.
  XNKID `0x00e51b0000000180` = instance << 32 | 0x180.
- **Sign-in.** It sent `0x0A` and `0x02000001` at start (l.207-208), then `0x09` whenever its
  UI opened.
- **Sessions.** Create logged "User 0 is hosting". JoinLocal, then Modify `0x2f` 5/1.
  JoinRemote did not enforce private slots (it only warned, l.1113, l.23920). There were 6
  Starts and no End or Delete logged.
- **Advertising.** 298-byte LIVE_OVER_LAN broadcasts to :39000, and QoS requests on :39001
  (l.1082). Ember replaces both with the room service.
- **Profile and storage.** The region setting failed (l.666). Title storage gave file not
  found (l.354, l.670). The game kept going.
- **TCP** was emulated over UDP with acks and a 0.5 s keepalive.

---

## 12. Address table (Steam → Community fc1d9604)

| Function | Steam | Community |
|---|---|---|
| Network boot: XNetStartup/XWSAStartup/XOnlineStartup | 0xBE35D0 | 0xBDE9C0 |
| XLiveInitializeEx + listener #1 | 0x56C7D0 | 0x56C340 |
| XNotifyGetNext loop / handler vf22 | 0x5CCB80 / 0x5CC940 | 0x5CC9D0 / 0x5CC790 |
| Sign-in poll (vf5) / refresh / privilege (vf16) | 0x5CE250 / 0x5CE870 / 0x5CE660 | 0x5CE010 / 0x5CE630 / 0x5CE420 |
| Presence contexts | 0x804F60 | 0x7FFD60 |
| Save-path XUID (patch `push 1`) | 0x7FE460 (byte 0x7FE4F9) | 0x7F9260 (byte **0x7F92F9**) |
| Invite info | 0x5D0CA0 | 0x5D07C0 |
| Region (profile 0x10040005) | 0x7A8F50 | 0x7A86E0 |
| Version string ("12:20:00_patch_01.07") | 0x7AC420 | 0x7ABBB0 |
| Session flags Game/Partner vf10 | 0x7B67A0 / 0x7B6770 | 0x7B5F30 / 0x7B5F00 |
| Host contexts + create | 0x7B17A0 | 0x7B0F30 |
| Create (join) / Create (host) | 0x7B8A60 / 0x7B8B20 | 0x7B81F0 / 0x7B82B0 |
| JoinLocal / JoinRemote | 0x7B7A10 / 0x7B7840 | 0x7B71A0 / 0x7B6FD0 |
| LeaveLocal ×2 / LeaveRemote | 0x7B7910, 0x7B7990 / 0x7B77A0 | 0x7B70A0, 0x7B7120 / 0x7B6F30 |
| Modify / Start / End / Delete | 0x7B7CD0 / 0x7B7EA0 / 0x7B7E20 / 0x7B7D70 | 0x7B7460 / 0x7B7630 / 0x7B75B0 / 0x7B7500 |
| MigrateHost / Arbitration | 0x7B7C10 / 0x7B7B50 | 0x7B73A0 / 0x7B72E0 |
| Overlapped poll state | 0x7B7F20 | 0x7B76B0 |
| Create done / join steps / start steps / migrate steps / teardown | 0x7B1310 / 0x7B3320 / 0x7B23C0 / 0x7B4BB0 / 0x7B5250 | 0x7B0AA0 / 0x7B2AB0 / 0x7B1B50 / 0x7B4340 / 0x7B49E0 |
| QoS listen (open / data) | 0x7AFE00 / 0x7B10C0 | 0x7AF590 / 0x7B0850 |
| SearchEx / SearchByID / search done / QoS lookup / QoS read | 0x7BE6D0 / 0x7BE570 / 0x7BE3A0 / 0x7BE170 / 0x7BDF50 | 0x7BDE70 / 0x7BDD10 / 0x7BDB40 / 0x7BD910 / 0x7BD6F0 |
| OnlineStateNotifier start / tick | 0x7A8B30 / 0x7A8A80 | 0x7A82C0 / 0x7A8210 |
| Local XNADDR / remote connect / remote accept / connect wait | 0x7C5AB0 / 0x7C6560 / 0x7C6A40 / 0x7C6870 | 0x7C5270 / 0x7C5D20 / 0x7C6200 / 0x7C6030 |
| Socket policies VDP/TCP/UDP create | 0xAFD640 / 0xAFD7F0 / 0xAFD880 | 0xAF8F70 / 0xAF9120 / 0xAF91B0 |
| Socket select read / write | 0x7C74F0 / 0x7C75C0 | 0x7C6CB0 / 0x7C6D80 |
| XHV create | 0x7A7840 | 0x7A6FD0 |
| Storage download result / rank estimate / WriteStats | 0x7ACA70 / 0x7B0D40 / 0x7AD630 | 0x7AC200 / 0x7B04D0 / 0x7ACDC0 |
| Search result → lobby entry (reads properties and contexts) | 0xB49790 | (not ported) |

---

## 13. Tests this contract implies (xlive unit tests, no game)

- **Overlapped.** Pending → done ordering. `InternalLow` is written last. A synchronous answer
  is accepted. Cancel. `ExtendedError` is 0 on success.
- **Two-call buffers** (SearchEx, SearchByID, Arbitration): 122 with a nonzero size, then
  fill. The size covers the worst case.
- **XNADDR ↔ IN_ADDR round trip** across 4 simulated members. The getpeername address equals
  the `XNetXnAddrToInAddr` value and the XNADDR.ina.
- **Session state machine.** Host: Create → JoinLocal → Modify → JoinRemote×3 → Start×N
  → LeaveRemote → End → Delete. Overfilled private slots do not fail. A closed (0x300)
  session disappears from search. Migrate with local and with remote `dwUserIndex`.
- **Search results** include the host's contexts and properties plus 0x20008007/0x40008109,
  laid out inside the caller's buffer.
- **QoS.** `pending` counts down to 0. A disabled listener sets flag 4. Data is round-tripped.
- **Sockets.** A non-blocking connect gives WSAEWOULDBLOCK, then write-ready. Accept is
  readable on the listener. Recv returns 0 after a peer close. `__WSAFDIsSet`. Stdcall stack
  sizes for every export (an assembly-level test that ESP is balanced, run against the
  ordinal table).

---

## Open questions

1. **Guest side unobserved.** No guest log exists. The SearchEx `dwProcedureIndex` comes from
   the strategy vf at +16 (not decompiled). Which of the XLAST queries 1..7 (13/10/4 filters)
   the game uses, and whether filtering only on 0x800A/0x800B/0x10000001 lists the right
   rooms: capture a guest XLLN log, or trace our own guest.
2. **Ranked.** The arbitration registrant layout the game reads (`0x7B7B50` allocates and
   passes the buffer), and what failing arbitration does. Until then the plan is to hide
   ranked mode.
3. **Invite join (§9) unproven.** Does `InvitationProcManagerXenon` run when the game sits in
   the online menu (or the title screen)? Which of SearchByID or a direct Create(join) does it
   call? Is `fFromGameInvite` enough, or does it check friends (`dword_11CF918` vf14)?
4. **Session start wait.** In `0x7B23C0` step 2 the game waits for `ctl+0x90` before
   `XSessionStart`. The code that sets it in standard (non-ranked) play was not found. Check
   that nothing xlive-side (for example an arbitration result) is needed.
5. **Advertised properties.** Is the advertisement refreshed on `XSessionModify`/`Start`, or
   only at Create? The game sets contexts before Create and again around Modify, so Ember
   serves the host's current values (guess).
6. **XUID prefix.** Whether any code tests the XUID's 0x0009 online prefix or XNKID kind
   bits (none found by reading; not searched exhaustively).
7. **XHV.** Is a failing `XHVCreateEngine` really harmless through a whole session with
   RegisterRemoteTalker paths? XLLN created a real engine. Verify in the two-instance e2e.
8. **XShowMessageBoxUI.** When `0xA64BB0` runs online, and whether the game needs the
   overlapped result (a button press) to dismiss an error state.
9. **Notifications.** Whether withholding `XN_LIVE_CONNECTIONCHANGED` has any effect (the
   handler ignores it; another listener might read it, but the 0xEF listener's handle is
   never polled).
10. **UDP 1001 broadcast.** Purpose unknown (system link?). Decide drop or fan-out once a
    trace shows traffic.
11. **Community ports not checked by reading.** The Community addresses come from unique
    masked-byte matches only. Spot-check them in `fix11.i64` once its analysis is done, and
    port `0xB49790`.
