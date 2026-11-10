# SFxT native online: spec from the XLLN trace (title 43430FA5)

Evidence: `xlln-debug-1.log`, 244,974 lines, about 33 min. It was recorded by the **host** (`PsychoblueSFxT`, XUID 0x00090000321b3188, XLLN instance/IN_ADDR 0x00e51b00), with title version 0x10000482 (v1.4 = base exe 13d70093, same code as Community fc1d9604). Peers came in over Radmin VPN (26.x). No client-side calls (search, connect) appear, because this machine only hosted. Helper outputs are in this folder: `ordmap.txt`, `func-counts.txt`, `timeline.txt`, `traffic.csv`, `tcp-payloads.txt`, `tlv.ps1`.

## 1. xlive.dll imports (113, all by ordinal; identical in 13d7 and fc1d)

`*` = called in the log. `o` = online-path, inferred: not logged by XLLN, or used only on the client side.

- Init/system: 5297 XLiveInitializeEx*, 5003 XLiveUninitialize, 5002 XLiveRender* (separate render thread 0x4148), 5030 XLivePreTranslateMessage, 5007 XLiveOnResetDevice, 5310 XOnlineStartup, 5311 XOnlineCleanup*, 51 XNetStartup, 52 XNetCleanup, 1 XWSAStartup, 2 XWSACleanup, 5270 XNotifyCreateListener*, 651 XNotifyGetNext*, 5251 XCloseHandle*, 1083 XGetOverlappedResult o, 1082 XGetOverlappedExtendedError o, 5254 XCancelOverlapped o, 5256 XEnumerate*
- Sign-in/user: 5262 XUserGetSigninState o, 5267 XUserGetSigninInfo o, 5261 XUserGetXUID o, 5263 XUserGetName o, 5265 XUserCheckPrivilege o, 5260 XShowSigninUI o, 5277 XUserSetContext* (logged as XUserSetContextEx), 5276 XUserSetProperty* (logged as ...Ex), 5331 XUserReadProfileSettings* (logged as ...ByXuid), 5377 XUserFindUsers, 5264 XUserAreUsersFriends o, 5314 XUserMuteListQuery o, 5312 XFriendsCreateEnumerator o, 5315 XInviteGetAcceptedInfo o
- Sessions: 5300 XSessionCreate*, 5327 XSessionJoinLocal*, 5326 XSessionJoinRemote*, 5322 XSessionModify*, 5318 XSessionStart*, 5332 XSessionEnd o, 5317 XSessionWriteStats o, 5336 XSessionLeaveRemote o, 5325 XSessionLeaveLocal o, 5330 XSessionDelete o, 5319 XSessionSearchEx o, 5320 XSessionSearchByID o, 5333 XSessionArbitrationRegister o (ranked), 5323 XSessionMigrateHost o
- Net/QoS: 73 XNetGetTitleXnAddr*, 60 XNetInAddrToXnAddr*, 57 XNetXnAddrToInAddr o, 65 XNetConnect o, 63 XNetUnregisterInAddr o, 66 XNetGetConnectStatus o, 75 XNetGetEthernetLinkStatus o, 62 XNetInAddrToString, 69 XNetQosListen* (inferred from XLiveQosReceiveRequest), 70 XNetQosLookup o, 72 XNetQosRelease o, 71 XNetQosServiceLookup
- Sockets: 3 XSocketCreate*, 11 XSocketBind*, 6 XSocketIOCTLSocket*, 7 XSocketSetSockOpt*, 13 XSocketListen o, 14 XSocketAccept*, 12 XSocketConnect o, 10 XSocketGetPeerName*, 15 XSocketSelect*, 24 XSocketSendTo*, 22 XSocketSend*, 20 XSocketRecvFrom*, 18 XSocketRecv*, 4 XSocketClose*, 27 XSocketWSAGetLastError, 34 XWSAFDIsSet, 38 XSocketNTOHS, 40 XSocketHTONS. XLLN logs all four send/recv calls as "XWSASendTo/XWSARecvFrom".
- Voice: 5008 XHVCreateEngine* (Register/UnregisterLocal/RemoteTalker, StartStop*ProcessingModes, SetPlaybackPriority)
- Stats/storage: 5281 XUserReadStats o, 5286 XUserCreateStatsEnumeratorByXuid o, 5284 ...ByRank o, 5346 XUserEstimateRankForRating o, 5345 XStorageDownloadToMemory*, 5305 XStorageUploadFromMemory o, 5309 XStorageBuildServerPathByXuid o
- Offline/UI/content: 5278 XUserWriteAchievements, 5280 XUserCreateAchievementEnumerator*, 5252 XShowGamerCardUI, 5275 XShowFriendsUI, 5206 XShowMessagesUI, 5216 XShowKeyboardUI, 5215 XShowGuideUI, 5266 XShowMessageBoxUI, 5365 XShowMarketplaceUI, 5372/5376 XMarketplaceCreateOfferEnumerator(ByOffering), 5367 XContentGetMarketplaceCounts, 5360 XLiveContentCreateEnumerator*, 5350 XLiveContentCreateAccessHandle*, 5355 XLiveContentGetPath*, 5349 XLiveProtectedVerifyFile*, 5034-5038 XLive(Create/Close)ProtectedDataContext/(Un)ProtectData/QueryProtectedDataInformation* (on worker threads), 5016-5021/5294/5295 XLivePBuffer*

## 2. Call sequence (game calls on main thread 0x3f28 unless noted)

1. **Sign-in:** XNotifyGetNext delivers 0x0a (SIGNINCHANGED) and 0x02000001 (LIVE_CONNECTIONCHANGED) (l.207). XUserSetContext 0x8001=0, 0=0, 1=1.
2. **Network bring-up when entering online** (l.330-350):
   - `XSocketCreate ... type (2), protocol (17). Is a VDP Socket.`, bound to **port 1002** (handle 0x11ac; a game thread 0x5bd8 reads it).
   - VDP socket bound to **port 1000** (0xe40, non-blocking): the battle stream.
   - **TCP** socket (type 1/proto 6, TCP_NODELAY) bound to **port 1000** (0xf24), listening.
   - UDP socket, SO_BROADCAST (0x20), bound to **1001** (0x13e4); no traffic seen.
   - XNetGetTitleXnAddr, then XHVCreateEngine with RegisterLocalTalker.
3. **Host** (l.698-775):
   - XUserSetContext 0x800A (GAME_TYPE)=1 (standard, not ranked), 0x800B=1, plus title contexts 2..0x10.
   - XUserSetProperty 0x10000001..3, 0x10000019.
   - `XSessionCreate User 0 is hosting`, then `XSessionJoinLocal ... private (yes)`.
   - `XSessionModify flags (0x0000002f) public (0/5) private (1/1)`: HOST|PRESENCE|STATS|MATCHMAKING|PEER_NETWORK, 6 slots. The XNKID is `0x00e51b0000000180`.
   - XLLN advertises the session with 298-byte LIVE_OVER_LAN broadcasts to :39000. That part is XLLN's own; ours must replace it.
4. **A guest joins** (l.1082-1113; the same order for all 7 joins):
   - On thread 0x598: `XLiveQosReceiveRequest QOS_REQUEST from 26.251.129.192:39001 sessionId 0x00e51b0000000180`.
   - About 1.1 s later, `XSocketAccept` on the TCP listener gives a connected socket to the peer's ephemeral titlePort (54851).
   - The game then calls GetPeerName twice, XNetInAddrToXnAddr, and XSocketSelect(write).
   - It receives the 281-byte join request (contains the peer XNADDR and gamertag "sokiee").
   - RegisterRemoteTalker, then the host sends a 493-byte reply plus 97 bytes.
   - `XSessionJoinRemote ... private (yes|no)`.
5. **Lobby / character select / stage:** all of it over TCP (§3).
6. **Session start:** the host sends StartLoad (TCP ch01 id 06, 682/736/770 B), then the `07` ready handshake, then `XSessionStart` (l.3483). The VDP input stream starts about 2.4 s later (l.3603).
7. **Battle end / rematch** (l.23864-25365):
   - TCP `05 00 01 04` (battle end), then phase messages 9→0x0a→0.
   - XUserSetContext 9=1, then `XSessionModify` with the same flags. XSessionEnd and XSessionWriteStats are not logged but are expected here.
   - Back to character select (phase 1..7), a new StartLoad, `XSessionStart` again: 6 starts on one session handle 0x13a8.
8. **Leave:**
   - When a peer drops: `TCP lost connection`, then XSocketClose, UnregisterRemoteTalker, XSessionModify.
   - When the host quits: XSocketClose sends REJECT, the four title sockets close, XHV is destroyed, `XOnlineCleanup` runs.

## 3. Traffic

Every game message uses the TLV `[u8 channel][u16 BE length][payload]`, several per packet. All integers are big-endian (the Xbox 360 wire format).

**VDP :1000 (battle).** The first u16 is the VDP game-data length; there is no voice data.
- 1v1: about **60 packets/s** (one per frame; gaps 16/17 ms, sometimes 0/33). Averaged over the windows it is 50-54/s.
- Sizes: 62 B is typical (3 records), 42/56/67 B also occur. With 3 members it is 82/102/122 B.
- Record `03 00 11`: `[slot u8][flags u8 07|00][01][frame u32][ack u32 or ffffffff][N x u16 buttons]`. N = 1..3 frames (length 0x0d/0x0f/0x11).

  ```
  3c 00 | 03 00 11 01 07 01 00 00 01 23 ff ff ff ff 00 00 00 00 00 00 | 03 00 11 01 07 01 00 00 01 21 ff ff ff ff ... | 03 00 11 01 07 01 00 00 01 25 00 00 01 24 ...
  ```
- In 1v1 the three records carry frames N, N-2 and N+2 (the last with ack N+1). In a 3-member session there is one more record. This looks like per-peer redundancy plus an ack.
- `01 00 02 02 18` is a keepalive/parameter (0x0218) sent about every 3 s, including in the lobby. `07 00 01 00 x2` is sent at battle start.
- Outbound VDP is **not logged** by XLLN. XllnThreadSocketMainSend to each player runs at about 54-57/s in battle (VDP + TCP keepalive + pings), so the stream is symmetric.

**VDP :1002 (ping):** 14 B, 1.4/s per peer. `0c 00 01 00 00 00 <u32 time> <sender IN_ADDR>` and the echo `0c 00 00 ... <our IN_ADDR 00 e5 1b 00>`. This is an RTT/clock probe.

**TCP :1000 (lobby/control, reliable).**

| ch | id | message (name guesses from RTTI `NetSys::*`) |
|---|---|---|
| 01 | 00 (278 B, guest) / 02 (270 B, host) | JoinRequest / JoinReply (XNADDR, XUID, gamertag) |
| 01 | 01 (305 → 437 B, +132 per member) | member list (JoinNewPlayer) |
| 01 | 04 (guest) / 05 (host), 15 B | PlayerStateChange request/notify |
| 01 | 06 (682-770 B) | **StartLoad** (serialized Battle::Setting) |
| 01 | 07 | start, with FILETIME `01 dd 3f bc 8c df fd cf` |
| 01 | 1a/1d/1e | small control |
| 01 | 02 0a + XUID | voice state |
| 05 | 05 `[slot][phase]` | flow phase sync 0..0x0a |
| 05 | 0c/0d/01/03/04/07/08-0a/0e | flow/briefing control |
| 06 | 05 | character cursor (3-letter code, e.g. `HUG`, `PSN`) |
| 06 | 06/07 | pick confirm |
| 06 | 08 | gems/settings |
| 06 | 09 | full roster (136/233/267 B) |
| 06 | 0c/0d | stage cursor/pick (`ANT`) |
| 07 | 00/01 | ready handshake |
| 03 | `[slot][val]` | per-player result/state, also sent once per round mid-battle |

- The host **echoes every guest message back to everyone, the sender included**: a star relay with the host deciding the order.
- XLLN's TCP is emulated over UDP (sequenced data, acks, KEEP_ALIVE every 0.5 s). Our transport must give the same stream semantics.
- The game embeds IN_ADDR/XNADDR values inside its payloads (pings, join). XNetGetTitleXnAddr, XNetInAddrToXnAddr and XNetXnAddrToInAddr must therefore be consistent across all peers.

## 4. More than 2 members / spectators

- The session allows 6 (5 public + 1 private). Up to 3 members were present: the host plus XUIDs a965b4c8 and b25b9f51. sokiee rejoined with new instance IDs 0x0020424a → 0x00f9276b → 0x002e26c4.
- Battles 5-6 (l.121895-244154): both remote peers stream inputs to the host at about 49/s each. Their records have slots 01 and 02 with the same frame numbers, and the host sends about 52/s to each. So the **host was spectating** a remote-vs-remote match, with full-mesh per-frame traffic.
- Battle 4: 1v1 against 0x002e26c4. The third member sent only keepalives, so it was idle, not spectating.
- No 2v2 with 4 humans was observed.
- The spectator round-2 bug fix sits at file offset 0x42249d = **VA 0x82309D** in the Input::Detail code. It is already applied in fc1d (`eb`); Steam has `74` at 0x82828D.

## 5. RE notes (FINDINGS.md = Steam unpacked 662b50cd unless stated)

| Item | Steam | Community fc1d |
|---|---|---|
| Input::Director vft | 0xE3EFEC | |
| Detail::Director vft | 0xE3F034 | 0xE3A004 (MementoTable) |
| Online{Born,Wait,Main,Idle,Spectate,Pre,Post}State vft | 0xE3F100/118/130/148/160/0D0/0E8 | |
| OnlineMainState::Update | **0x827130** | **0x821F40** (24 identical bytes, this session) |
| Lockstep gate | **0x827900** | **0x822710** (identical apart from relocations) |
| readPads | 0x828520 | 0x823330 |
| BriefingRoom chara apply | 0xACE010 | **0xAC9890** (prologue signature match only) |
| StartLoad host / guest | | 0x7C0AD0 / 0x7B3B60 (Match.cxx) |

- OnlineMainState::Update: after ≥120 frames with no remote progress it sets director+0x20108.
- The lockstep gate keeps 0x800-entry per-player rings. The Detail::Director memento holds 0x20020 B = 2 players x 0x800 frames x 0x20.
- BriefingRoom chara apply (0xACE010): `BriefingRoom::CharaSelectEvent` vf8_o160 turns a received chara struct into SetChara.
- NetSys/PartnerGameSetting only carry data; SetChara is the injection point.
- NetSys classes (Steam vft): Session_XLive 0xE473E4, SessionHolder_XLive 0xE47004, SessionFinder_XLive 0xE46948, SessionMultiplexer 0xE467A0, PartnerGameSetting 0xE46A04, StartLoad 0xE46728, KeepAlive 0xE46BE4, JoinRequest/Reply 0xE46F64/0xE47310, StartBattle 0xE471E8, ReturnToLobby 0xE46738, MigrateRequest 0xE47340.

## 6. Open questions

1. The client side: XSessionSearchEx properties/contexts, XNetQosLookup, XNetXnAddrToInAddr, XNetConnect, XSocketConnect order. **Capture a guest-side XLLN log.**
2. Outbound VDP payloads and the exact meaning of the records (ack vs redundancy, flag 07/00, the N+2 lead = input delay?). We need a send hook or XLLN trace of VDP sends.
3. Whether the host relays VDP between the two players in a 3-member session, or the players talk peer to peer.
4. A mapping from TLV channel/id to the NetSys message classes (serialize vfuncs, SessionMultiplexer dispatch).
5. XSessionEnd/WriteStats/Leave/Delete args and order; the ranked path (arbitration, TrueSkill stats).
6. Where the game polls VDP and feeds the 0x822710 rings, and how the ≥120-frame stall flag acts on disconnects. This is the GGPO swap point.
7. Port 1001 broadcast socket purpose; voice (XHV) payload path when enabled.
8. Verify 0xAC9890 and confirm the Community vftables for the Online*State classes.
