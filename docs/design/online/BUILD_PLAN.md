# SFxT native online: build plan for phase 2 (build) and phase 3 (test)

Status: plan (2026-11-08). This plan merges the six specs in this folder: `XLIVE_API.md`, `TRANSPORT.md`,
`BATTLE_INPUT.md`, `ONLINE_FLOW.md`, `TEST_PLAN.md` and `EMBER_PORT.md`. It also draws on `TRACE_SPEC.md` and
`../SFXT_ONLINE.md`. Addresses are **Community Fix v1.1 (fc1d9604)** unless marked S: (Steam unpacked
662b50cd). All paths are relative to the `sfxt` checkout.

How to read it: §1 lists the decisions where the specs disagree. §2 holds the frozen interfaces that every
package must honour. §3 lists the packages, in waves. §4 lists the unknowns and the experiment that settles
each one. §5 covers the file ownership rules that keep the worktrees conflict-free.

---

## 1. Contradictions between the specs, resolved

| # | Topic | Specs disagree | Decision (binding) |
|---|---|---|---|
| D1 | Input ring layout | FINDINGS/TRACE §5/ONLINE_FLOW Q9: "2 players x 0x800 x 0x20". BATTLE_INPUT: 4 rings x 0x800 x 16 B. | **BATTLE_INPUT** (the ctor loops 4 rings of 0x8008 B; the memento is 0x20020 B). ONLINE_FLOW Q9 is void. |
| D2 | What 0x822710 is | SFXT_ONLINE/TRACE: the "lockstep gate". BATTLE_INPUT: the spectator/replay stream writer. | **Stream writer.** The GGPO swap point is the round reset **0x823040** (slot masks) plus the message handler **0x823600** (force mode 1). |
| D3 | What a GGPO player is | BATTLE_INPUT: one per machine, 8-B input. EMBER_PORT B4: one per fighter slot, 4-B input. | **One GGPO player per playing machine, 4-B input = 2 x u16 pads** (the machine's lowest owned slot in the low half, its second slot in the high half). GGPO matches endpoints by address, so a local pair cannot be two remote players. A GGPO spectator stream carries at most 18 B (`GAMEINPUT_MAX_BYTES 9 x 2`), and 4 machines x 8 B would overflow it, while 4 x 4 B = 16 fits. A machine owns at most 2 slots; with more, it refuses netplay. The wire already truncates masks to 16 bits. This also closes BATTLE_INPUT Q8: the input size stays `sizeof(DWORD)`, as today. |
| D4 | Spectator input path | EMBER_PORT: the game's `OnlineSpectateState` keeps running. BATTLE_INPUT: clear D+0x14 and run offline-style. | **BATTLE_INPUT**: the pre-reset hook clears D+0x14, the spectator machine is a GGPO spectator of the GGPO host, and Input::Stream is not used. |
| D5 | Multi-instance patch | SFXT_ONLINE: "byte patch applied by the sidecar". TEST_PLAN: fc1d already has it. | **TEST_PLAN**: the sidecar verifies 0x56C659. `eb` → built in. `75` → patch (13d7). Anything else → log and fail preflight. |
| D6 | Member addresses | XLIVE_API: `10.231.R.M`, xlive-made. TRANSPORT: `0.0.g.(s+1)`, bridge-assigned. | **TRANSPORT** (I1): the bridge or hub is the authority, and a generation per rejoin keeps a stale RemotePeer from matching. XLLN's `0x00e51b00` shows a 0 top byte works. |
| D7 | One-PC transport | TEST_PLAN: an in-xlive "loopback transport" with rendezvous files (`SFXT_E2E_RUN`). TRANSPORT: `sfxt-bridge hub`. | **Hub** (a new subcommand of the bridge binary). xlive has exactly one real transport (LinkTransport); FakeTransport is for unit tests only. `SFXT_E2E_RUN` rendezvous is dropped. |
| D8 | Impairment env/syntax | `SFXT_BRIDGE_IMPAIR` "delay=..,loss=0.02" vs `SFXT_IMPAIR` "<seat\|*>:..., loss=<pct>". | **`SFXT_IMPAIR`** + `SFXT_IMPAIR_SEED`, syntax I7 (loss in percent on the CLI, probability inside). |
| D9 | Member cap | TRANSPORT: 4. EMBER_PORT: 6 (5+1 session slots). | **6 members** (`MAX_MEMBERS = 6`, bridge says `FULL` to the 7th). Tests cover 2-4 plus the 7th refused. |
| D10 | Joining a session | XLIVE_API/ONLINE_FLOW recommend the GFWL invite path. TRANSPORT: Ember room first. | **Room first, room-scoped search.** A member joins the Ember room (bridge/hub) before LIVE online. `XSessionSearchEx` returns only sessions hosted in that room, so the game's own Search finds the room host. The invite path is a later package (INV). |
| D11 | Overlapped style | TEST_PLAN: "IO_PENDING, completion on next pump". XLIVE_API: either works, the game polls. | **Every op completes before it returns.** With an XOVERLAPPED: fill `InternalHigh`/`dwExtendedError`, write `InternalLow` last, set `hEvent` if given, then return 997. Without one: return the result. xlive has no pump thread for ops. Search and QoS answer from the cached room state. |
| D12 | Slot overflow | TEST_PLAN: "7th member → full error" in XSessionJoinRemote. XLIVE_API: never fail (XLLN evidence). | **Never fail JoinRemote.** Fullness is enforced only by the bridge (D9). |
| D13 | VDP protocol number | TEST_PLAN §3.4: "VDP = type 2 / proto 17". | **VDP = (2, 2, 254)**, UDP = (2, 2, 17) (code in TRANSPORT §1.2). |
| D14 | Startup notifications | XLIVE_API: 0x0A only. TEST_PLAN: 0x0A and 0x02000001. | **Both, once**, after the first `XNotifyGetNext` (as XLLN did). |
| D15 | Online menu item | XLIVE_API: retire the redirect. ONLINE_FLOW: put it behind a switch. | `SFXT_NATIVE_ONLINE` (default 1 when Ember xlive is loaded, i.e. `EmberNet_Version` resolves). Case 2 runs the native 0xB339AB **when this instance has a seat**, and otherwise opens the room overlay. This also enforces D10. |
| D16 | Labels | TEST_PLAN: `unit/impair/network/e2e`. Ember's `sf4e_check_test_labels` allows `unit ui room ggpo replay training discord helper rust sdk publisher script network`. | Use **unit, ggpo** (impairment), **network**, **script** (verdict/PowerShell). Game e2e is not a ctest: it is `scripts/e2e/Invoke-E2e.ps1`. |
| D17 | `mode:` line source | TEST_PLAN Q2: where the mode object lives. | Log from the existing flowRow hook (C 0xBD2900): `flow: <state> <kind> <message>`. No new RE needed. |
| D18 | GGPO patches | SFXT_ONLINE: 14. | 17 on the V2 line (EMBER_PORT B1); `event-queue-size` (port-version 18) comes with EP. |
| D19 | Ember base | SFXT_ONLINE: `nightly-next`. | **`arcade-full-room~1` = 23760a0c7** plus 2 re-applied commits, on a new `sfxt-v2` branch (EMBER_PORT A4). |
| D20 | Delay / timeout | EMBER_PORT: Ember's Auto range is 1..3 with an 8 s timeout. SFxT uses 2..4 and 10 s. | **Keep SFxT's 2..4 and 10 s** for phases 2-3 (proven in the field). Adopt the Ember headers later as a separate change. |
| D21 | Defensive VDP drop | BATTLE_INPUT §7.1: optionally drop ch3 kind-1 records in xlive. | **Off.** M3 checks that none are sent (xlive counts ch3 kind-1 TLVs per battle and logs them). |
| D22 | Ordinal 8 | XLIVE_API: not imported. TRANSPORT/TEST_PLAN: export it. | Export **114** (113 + 8); 8 answers SO_TYPE/SO_ERROR only. |
| D23 | Compat stub | Who answers the 44 offline ordinals. | **Ember's xlive.dll, all of them (COMPAT, 2026-11-10).** Until then: `.def` forwarders to `sfxt_xlive_compat.dll` (b332a5bd), found by the loader in the game folder, which only the test install had (U14), so the launcher gave every player PC the game's own xlive.dll (XLiveLessNess). Ember's answers are the stub's, return and writes, except where the stub was wrong in a way the game cannot rely on (XLIVE_API §10b); the 7 broken-cleanup exports (62, 34, 5309, 5377, 5346, 5266, 5376) pop their arguments. No forwarder, no LoadLibrary of another xlive; the launcher always gives the game Ember's (`SFXT_XLIVE=game` is the way back). |
| D24 | Who starts the sidecar | `xlive_bridge.c` calls `SfxtSidecar()` from 5297. | The launcher injects the sidecar (Detours, as now). **Ember xlive.dll has no import on the sidecar**, so it stays unit-testable. 5297 returns S_OK and starts the link client. |

---

## 2. Frozen interfaces (packages must implement these exactly; changing one needs a plan update)

### I1. Seats, member addresses, identity

- Seat `s` is 0..5. The generation `g` is 1..255 and increments each time the seat is handed out in this room.
  The bridge host or the hub assigns both (lowest free seat, or `HELLO.requestedSeat` in hub mode).
- IN_ADDR (network order bytes): `00 00 g (s+1)`, never 0 or 0xFFFFFFFF.
- XNADDR (36 B, identical on every peer): `ina = inaOnline = IN_ADDR`, `wPortOnline = htons(1000)`,
  `abEnet = 'E' 'M' 00 00 g s`, `abOnline = roomNonce[8] ‖ s ‖ g ‖ 'S' 'F' 'X' 'T' ‖ 00 x6`.
  BETA4 (supersedes BETA3's seat-time switch): the XNADDR xlive publishes is one per machine for the whole process, its
  **identity XNADDR** (`ina = inaOnline = 0.0.255.255`, never I1; `abEnet = 'E' 'I' 00 x4`, `abOnline = 'S' 'F' 'X' 'I' ‖ XUID (LE) ‖ 00 x8`):
  XNetGetTitleXnAddr answers it with 0x66 from boot (before the seat and after it), and every member record, session
  host address (XSESSION_INFO, search results, invites), XNetInAddrToXnAddr, XNetXnAddrToInAddr and QoS lookup uses it.
  The I1 XNADDR above stays the bridge's wire value only (SEAT/MEMBER frames); xlive never publishes it. Routing stays
  on the I1 IN_ADDR: identity XNADDR → XUID → member → its seat's IN_ADDR (unique per member, new per generation; a
  rejoin keeps the XNADDR). Beta 3 published the identity XNADDR before the seat and the I1 one after it, so a game
  booted before the room kept two XNADDRs for one host and opened two TCP connections (select hung on NOB_0405).
  Sockets (BETA4): a second dial to a peer and port the module already has a stream to (same local port) opens no
  connection; it is merged into that stream (sends there, reads nothing), so a pair has one TCP connection.  `roomNonce` = 8 random bytes chosen by the bridge host or hub at start.
- XNKID: chosen by the host xlive in `XSessionCreate`: 8 random bytes with `ab[0] = 0x80 | (rand & 0x0F)`.
  XNKEY: 16 random bytes.
- XUID: `SFXT_XUID` (hex) if set; else `0x0009_0000_E2E0_0000 | SFXT_INSTANCE` if `SFXT_INSTANCE` is set; else
  `0x0009 << 48 | (FNV1a64(MachineGuid ‖ name) & 0xFFFF_FFFF_FFFF)`. The name is `SFXT_NAME`, else the Windows
  user name; ASCII, at most 15 characters; else "Player". The offline XUID stays `0x1000100010001000` (flag 2).
- Player name (NAME, 2026-11-19; superseded 2026-12-04: the sidecar owns the name, `src/ember/PlayerName`, and xlive takes
  it through the sidecar's export, `src/xlive/include/SidecarPlayerName.hxx`; `ember-settings.json` is gone): the name xlive signs in with and puts in HELLO is `SFXT_NAME`, else Settings' player
  name (`player.displayName` of `ember-settings.json` version 1 in the I11 data folder, when it has a printable
  character), else the Windows user name, each cleaned as the room cleans names (printable ASCII without the spaces
  around it, at most 15; `room::CleanName`), else "Player". The XUID hash keeps `SFXT_NAME`, else the Windows user name,
  cleaned as above (unchanged): a rename never changes the XUID. While the game runs the sidecar passes a new name with `EmberNet_SetName` (I6); it
  is the sign-in name from then on (the game itself asks once, at its start: its own screens show a rename from the next start; checked 2026-11-19, two-PC run) and the HELLO of every later connect (a room's bridge is new per room, and Settings
  locks the name inside a room). With `SFXT_NAME` set the name never changes (the e2e harness).
  The one rule (Beta 14): `room::PlayerName` is that cleaning on the sidecar's side (`CleanName` adds the "Player <n>"
  fallback); the sidecar cleans a loaded `displayName` and the Windows user name with it (else the Windows user name,
  else "Player"), and the public list's name and a created room's name are the seated member's (the bridge's, as xlive
  cleaned it), Settings' only before the seat.
  xlive reads the file by `xlive::kSettingsFile` / `kSettingsVersion` (`src/xlive/core/SettingsFile.hxx`, no sidecar
  code linked); SfxtEmberSettings asserts at compile time that they equal `ember::settings::kFileName` / `kVersion`.
  One difference stays: xlive takes a saved name only when it is 1..31 bytes without control bytes, while the sidecar
  loads any text and cleans it. For a saved name xlive refuses, xlive signs in for that session with the Windows user
  name. The sidecar pushes its cleaned name at once (`EmberNet_SetName`, rooms use it), but the game's own screens show
  the Windows user name until a start after Settings has saved the cleaned name.
- A duplicate XUID in one room is refused (hub/bridge answer `0x13`-style close, see I2 `0x04 DENY`).

### I2. Local link protocol (xlive.dll ⇄ bridge or hub), version 1

- TCP `127.0.0.1:L`, where `L = SFXT_LINK_PORT`, default `B = SFXT_BRIDGE_PORT` (default 17000).
- Frame: `[u32 LE n][u8 type][n-1 bytes body]`, n ≤ 65536. Integers are LE. IN_ADDR is 4 raw bytes; XNADDR is 36
  raw bytes; strings are u8 length + UTF-8.

| Type | Dir | Body |
|---|---|---|
| 0x01 HELLO | x→b | u16 ver=1, u32 pid, u8 requestedSeat (0xFF any), u16 portBase B, u64 xuid, str name |
| 0x02 SEAT | b→x | u8 seat, u8 gen, 4 ina, 36 xnaddr, 8 roomNonce |
| 0x03 MEMBER | b→x | u8 seat, u8 gen, u8 up (1/0), 4 ina, 36 xnaddr, u64 xuid, u16 rttMs (0xFFFF unknown), str name. Sent for every member on SEAT, on every change, and when rtt changes by ≥2 ms (at most 1/s per member). rttMs (DELAY, 2026-11-09) is the round trip between the two members through the real path, impairment included, as the bridges probe it (I3 kind 4); until a probe has answered (or with a bridge from before DELAY), the sum of both QUIC hops to the host (0 in the hub); once one has, the last measure holds while no probe answers (the hop sum does not come back for that member generation) |
| 0x04 DENY | b→x | u8 reason (1 FULL, 2 DUPLICATE_XUID, 3 VERSION); then the bridge closes |
| 0x10 TCP_OPEN | x→b | u32 conn (high bit 0, xlive-allocated), u16 srcPort, u8 dstSeat, u16 dstPort |
| 0x11 TCP_INCOMING | b→x | u32 conn (high bit 1, bridge-allocated), u8 srcSeat, u8 srcGen, u16 srcPort, u16 dstPort |
| 0x12 TCP_ACCEPTED / 0x13 TCP_REFUSED | both | u32 conn (b→x answers OPEN; x→b answers INCOMING) |
| 0x14 TCP_DATA | both | u32 conn, bytes (≤16 KiB per frame) |
| 0x15 TCP_FIN / 0x16 TCP_RESET | both | u32 conn |
| 0x20 SESSION_PUT | x→b | the SessionRecord below. The bridge stores it per (seat, xnkid) and broadcasts it to every member, the sender included, as 0x21 |
| 0x21 SESSION | b→x | u8 hostSeat + SessionRecord |
| 0x22 SESSION_DEL | x→b: 8 xnkid · b→x: u8 hostSeat, 8 xnkid (also sent when the host member goes down) |
| 0x30 LINE | x→b: u8 dstSeat (0xFF all others), bytes UTF-8 · b→x: u8 srcSeat, bytes |
| 0x3F BYE | x→b | (empty) |

SessionRecord: `8 xnkid, 16 xnkey, u32 flags, u32 maxPublic, u32 maxPrivate, u32 filledPublic,
u32 filledPrivate, u32 startCount, u8 qosEnabled, u16 qosLen, qos bytes, u16 nCtx, nCtx x {u32 id, u32 value},
u16 nProp, nProp x {u32 id, u8 type, u16 len, bytes}`. The property bytes are the XUSER_DATA value in LE (int32,
int64, double, float, FILETIME), a UTF-16LE string with its NUL, or binary.

- Datagrams use UDP `127.0.0.1:L`. xlive sends from its own socket (bound to `127.0.0.1:0`):
  `[u8 kind][u8 seat][u16 LE srcPort][u16 LE dstPort][payload]`, with kind 1 VDP, 2 UDP, and 0 REGISTER (empty,
  sent every 1 s after SEAT until the first `kind 0` echo). Going out, `seat` = destination (0xFF = all others);
  coming in, it is the source. Payloads pass through byte for byte.
- Ordering: frames from one member arrive in send order at every receiver (hub and host relay in order).

### I3. Bridge ⇄ bridge (QUIC), ALPN `sfxt/net/2`

- Control: one bi-stream per guest, framed as I2, carrying 0x01 (guest → host: the xlive's HELLO fields), 0x02,
  0x03, 0x04, 0x20/0x21/0x22 and 0x30, relayed by the host to the destination seat(s).
- Datagram header (8 B): `[u8 0x20|kind][u8 src][u8 dst][u8 srcGen][u16 BE srcPort][u16 BE dstPort]`, kind 1 VDP,
  2 UDP, 3 GGPO, 4 PROBE. When the size is above `max_datagram_size()`, the datagram goes on one uni stream with the same
  header.
- PROBE (DELAY, 2026-11-09; `rust/sfxt-bridge/src/probe.rs`): ports 0, payload `[u8 op (0 ping, 1 pong)][u64 LE stamp]`
  (9 B). Every bridge pings every other up member every 250 ms, impaired at its origin as a GGPO datagram to that seat
  (I7 probe draws); the member's bridge answers with a pong of the same stamp, impaired at its own origin; the host
  relays a guest-to-guest probe as it relays GGPO. The prober's round trip per member is the upper median of its
  samples of the last 2 s. It is what that bridge's xlive is told as MEMBER rttMs (I2; the host also tells each guest
  its own measure of host⇄guest) and prints as `RTT <s> <ms>` (I5). Wire-compatible: a bridge from before it drops the
  unknown tag, so nothing answers and the MEMBER rtt stays the hop sum. The hub has no wire: it draws the same two legs
  per ordered member pair without a packet and tells them in MEMBER.
- Virtual TCP: one bi-stream per connection per hop. Open header (14 B):
  `'T' 0x02 src dst srcG dstG srcPort(BE16) dstPort(BE16) conn(BE32)`. The far end answers 1 byte (1 accept, 0
  refuse); then raw bytes flow. FIN = stream finish, error = RESET_STREAM.
- Topology: a star. A guest sends everything to the host; the host delivers or forwards by `dst`. The legacy
  forced-room protocol (`sfxt/ggpo/1`, `host <port>`/`join <t> <port>`, `!pair`) is kept unchanged in
  `legacy.rs` until package R5.

### I4. Real loopback ports per instance (base B)

| Port | Bound by | Use |
|---|---|---|
| L (= B unless `SFXT_LINK_PORT`) | bridge or hub (TCP + UDP) | I2 local link |
| B+9 | sidecar (GGPO `ggpo_start_session` / `start_spectating` local port) | GGPO |
| B+10+s, s = 0..5, s ≠ own seat | own bridge, or the hub for each instance (from HELLO.portBase) | GGPO remote endpoint for seat s; delivers seat s's GGPO to `127.0.0.1:B+9` from this socket |
| 7000/7001 | legacy forced room only | unchanged |

E2e: instance n uses B = 17000 + 100n. The hub uses `--link 16900`, and every instance sets
`SFXT_LINK_PORT=16900`. In an instance group of the test PC (E2E-SPEED, matrix.json `machines.testpc.groups`), n is
the game's slot there and the link is the group's: group a (slots 0, 1) is the same as above, group b (slots 2, 3)
uses B = 17200 and 17300 with `--link 16910`, so two such rooms run on one machine at once.

Default-base probe (BETA, 2026-11-16): B's default (17000) is probed for usability at the sidecar's startup, before
xlive reads it. When `SFXT_BRIDGE_PORT` is unset (or not a usable base), the sidecar binds-tests TCP listen + UDP on
`127.0.0.1:B` — the same two sockets the bridge's link server binds (rust/sfxt-bridge `LinkServer::bind`) — and, if they
do not bind (a port the OS reserves, e.g. 17000/17100 on some machines), steps B up by 1000 within the
`kMinPortBase..kMaxPortBase` window to the first base that binds, then exports it (`SetEnvironmentVariableW` +
`_wputenv_s` `SFXT_BRIDGE_PORT`) so the sidecar's `--base` and xlive's `PortBaseFromEnvironment` agree on one base. A set
`SFXT_BRIDGE_PORT` still pins B unprobed. The chosen base can therefore differ from 17000 without the player setting
anything; the Create-time port-busy retry remains for a transient clash from a just-left bridge.

### I5. Bridge CLI and stdout

```
sfxt-bridge hub  --link <L> [--impair <cfg>] [--seed <n>]
sfxt-bridge host --base <B> [--local] [--impair <cfg>] [--seed <n>]
sfxt-bridge join <ticket|code> --base <B> [--local] [--impair <cfg>] [--seed <n>]
sfxt-bridge host <udp_port> | join <t> <udp_port> | list          (legacy, unchanged)
stdout: LINK <L> · TICKET <node-id>[@<ip:port>,...] · CODE <c> · CODE-ERROR <r> · JOIN-ERROR unreachable · FULL ·
        SEAT <s> <g> · MEMBER <s> up <name> · MEMBER <s> down · RTT <s> <ms> (host/join, once a second per member
        measured: I3 PROBE) · PUBLIC <version> <name> · PRIVATE (the host took that stdin command; PUBLIC-ROOMS,
        2026-11-16) · LISTED <players>/<capacity> · UNLISTED (the list service has the room / stopped having it) ·
        STATS sent <n> dropped <n> delayed_ms_mean <x> (at exit; probes are not counted)
stdin:  !public <version> <name> · !private · !impair <cfg> · close = leave
```
B165 (Beta 14): a native host lists its room only while its endpoint has a home relay (`quic_link::home_relay`: a relay it is connected to), so the list never offers a host that no guest off its LAN can reach; it logs `home relay: <url>|none` on stderr at its first look (once a second, with the Lister's tick) and on every change, and a relay lost while listed unlists it (`UNLISTED`) until one is back.
PUBLIC-ROOMS (2026-11-16): a native host announces `rooms::LISTED_CAPACITY` = 4 seats to the list service, not
`MAX_MEMBERS` (6): the deployed `sfxt-rooms` accepts `capacity` 2..=4 (`validate`), answered every native announce of
6 with 400, and `post_room` reported nothing, so no native room was ever listed (the legacy bridge announced 4, which is
why public rooms worked before the native room). A room with 4 members counts as having no open seat. `post_room` now
says a refused or failed announce on stderr once per change (`room list: announce refused: <status>`), the host prints
the lines above, and `server/sfxt-rooms` takes `MAX_CAPACITY` = 6 from this change on; once the deployed service is
updated, `LISTED_CAPACITY` goes back to `MAX_MEMBERS`. Deferred from the Beta 12 review (2026-11-16; none
changes behaviour on the wire or in a frame): the Lister re-announces every 1 s while the service refuses (as the
legacy path always did) and its failure-log dedupe is a process static — retry at a named 5 s (not REFRESH: a 30 s
cadence would let a listing lapse past the service's 90 s expiry) with the state on the Lister; `rooms::list` still
says nothing for a 2xx with a bad body; `Online::publicEpoch_` duplicates the per-room reset `Open()` already does
(reset `publicListed_` there instead). Also: `net.rs` awaits the Lister's tick inline in the `select!`, so an
unreachable service (8 s client timeout) stalls the host's stdin handling for that long.
`SEAT` names the bridge's own xlive (the host's is always seat 0); the hub, which serves every member, prints one per member.

The ticket's addresses (PATH, 2026-11-09): with `--local` the bound 127.0.0.1 sockets; otherwise the host's loopback and private interface addresses (10/8, 172.16/12, 192.168/16, fc00::/7), at most 8 (the sidecar's 511-character buffer), never a public one. Their order (TICKET, 2026-11-09): the IPv4 then the IPv6 addresses of real interfaces, the one holding the default route first, then those of virtual adapters (WSL, Hyper-V, VMware, VirtualBox, Docker switches without the default route; tunnels and VPNs even with it) and loopback, IPv4 first; past 8, the virtual ones are what falls off. A short code stores the same ticket, renewed with the addresses of the moment. A guest dials them and runs Iroh's address lookup as well (the relay), so a ticket from another network costs nothing.

The link port (B165, Beta 14): `LinkServer::bind` waits up to `link::BIND_WAIT` (3 s) while 127.0.0.1:L is in use (host, guest, hub and every respawn), saying `link port <L> is in use; waiting up to 3 s for it` on stderr once, then fails with AddrInUse as before. A bridge told to leave holds L for up to about 1.3 s while it closes, and the next one binds L at once (a host spawned while this PC's guest bridge was still seated: SFXT-9 AddrInUse). No SO_REUSEADDR (on Windows it would let a bridge take xlive's live link). The sidecar's host-create waits `kNativeHostLinkMs` (4.5 s) for LINK before it takes the spawn as open.

`JOIN-ERROR unreachable` (B165, Beta 14): a guest whose dials all went unanswered for `CONNECT_TIMEOUT` (50 s) prints it, then exits with 1. A closed room and an offline or cut-off host look the same from the guest. The sidecar reads it as `NetFault::HostUnreachable` ("the room is closed or its host went offline: ask for a fresh code") and does not report the exit. A guest bridge that ends before `LINK` without CODE-ERROR, JOIN-ERROR or a port clash is `NetFault::BridgeStopped`, not an old bridge (a guest prints LINK only once it reached its host); a host's silent end before LINK stays `OldBridge`.

`CODE-ERROR <r>` (TICKET, 2026-11-09): `short_busy` (the service answered 429 or 503: too many live codes, 16, or requests from this network address), `short_unavailable` (no usable answer), `short_unknown` (a guest's code has no record), `malformed`. A host prints it at most once and keeps storing (after 20 s, doubling to 5 min, or the service's `Retry-After`), then prints `CODE <c>` when a store succeeds; meanwhile it is shared by its ticket. A guest asks 3 times while the service is busy or unreachable, then prints it and exits. What happened (the HTTP status, or why it could not connect) goes to stderr as `room code: ...`.

Bridge stderr (not parsed by the e2e verdict, read by people): `connected: <relay <url>|direct <ip:port>>, max_datagram_size <m>, rtt <r> ms` at connect (`guest connected: ...` on the host), then one `path to <peer>: <old> -> <relay <url>|direct <ip:port>>, rtt <n> ms (paths: <relay <url>|direct <ip:port>> <ms> ms, ...)` for every change of the path a connection sends on (the selected one starred), and `path to <peer>: opened|closed direct <ip:port>` as direct paths come and go (`quic_link::watch_paths`).

Bridge stderr, read by the sidecar (CR, 2026-11-10; the sidecar merges the bridge's stderr into the pipe it reads):
`PANIC <dump path>|- thread '<name>' at <file>:<line>:<col>: <message>` from the panic hook (`src/panic.rs`), in `main`
or any task, once its minidump and note are in the reports' pending folder (`SFXT_REPORTS_PENDING`, else
`<data dir>\reports\pending`; `-` when no dump could be written); the default hook's own lines follow. The sidecar sends
that dump to Bugsink. `SFXT_CRASH_TEST=bridge-panic|bridge-exit` (I11) makes the bridge panic, or exit with 3, as it
starts. A non-zero exit the sidecar did not ask for (not after `CODE-ERROR`, `JOIN-ERROR` or a panic) is reported too.

### I6. EmberNet C API, exported by Ember's xlive.dll (header `src/xlive/include/EmberNet.h`)

The sidecar resolves these with `GetProcAddress(GetModuleHandleW(L"xlive.dll"), ...)`. When they are missing,
it keeps the legacy behaviour.

```c
typedef struct { int seat, gen, up, rttMs; unsigned ina; unsigned long long xuid; char name[16]; } EmberNetMember;
int  __cdecl EmberNet_Version(void);                                  // 1
int  __cdecl EmberNet_Self(EmberNetMember* out);                      // 1 = seated, 0 = no seat yet
int  __cdecl EmberNet_Members(EmberNetMember* out, int max);          // count, self included
int  __cdecl EmberNet_SendLine(int seat /* -1 = all others */, const char* utf8);   // 0 ok
int  __cdecl EmberNet_PollLine(int* fromSeat, char* buf, int cap);    // 1 = got one, 0 = none
int  __cdecl EmberNet_PortBase(void);                                 // B
int  __cdecl EmberNet_SessionStarts(void);                            // XSessionStart count on the current session
int  __cdecl EmberNet_AcceptRoomInvite(void);                         // HOOKS: 1 posted, 0 not yet, -1 never here
int  __cdecl EmberNet_SetName(const char* name);                      // NAME: 1 the name now, 0 kept (SFXT_NAME), -1 not up
```

NAME addition (2026-11-19): `EmberNet_SetName` (ordinal 6009) is optional the same way: an xlive.dll without it is
still Ember's, and the room then keeps the start-up name (I1) until the next launch. It answers -1 until xlive's link has
its HELLO (the sidecar asks again), and a name with nothing usable is the Windows user's, as at startup.

HOOKS addition (2026-11-10): `EmberNet_AcceptRoomInvite` (ordinal 6008) is optional. The sidecar resolves it apart
from the seven above, so an older xlive.dll (without it) is still Ember's and the sidecar's guest then enters the
lobby without an invite (the FLOW walk). A guest seated in an Ember room calls it once the room host said `lobby open`
(I8): xlive keeps an `XINVITE_INFO` for the newest cached SESSION record of seat 0 (an open one first: invitee = own
XUID, inviter = seat 0's XUID, title 0x43430FA5, hostInfo = the record's XNKID and XNKEY with seat 0's XNADDR from the
room, `fFromGameInvite` TRUE) and posts `XN_LIVE_INVITE_ACCEPTED` (0x02000002, param 0) to every listener whose areas
take LIVE; `XInviteGetAcceptedInfo(0, ...)` then answers it with 0 until the next accept, the host's SESSION_DEL of
that session, or a new seat or link (else 1, as before). 0 = no record of seat 0 cached yet (or seat 0 not up); -1 =
no seat, the room host itself, or before XLiveInitializeEx. `EMBERNET_VERSION` stays 1.

### I7. Impairment model (shared by the C++ proxy and the Rust bridge; golden `tests/data/impair-golden.json`)

```
cfg := rule (';' rule)* ; rule := target ':' kv (',' kv)* ; target := seat | '*'
kv  := class=vdp|udp|ggpo|tcp|all | delay=<ms> | jitter=<ms> | loss=<pct> | drop_every=<n> | outage=<at_ms>+<len_ms>
per packet n on link L (L = src*8 + dst):
  r = splitmix64(seed ^ (L << 32) ^ n);  u = (r >> 11) * 2^-53
  drop if armed && ((drop_every && (n + 7*L) % drop_every == 0) || u < loss || in outage)
  due = now + delay + floor(u01(splitmix64(r)) * (jitter + 1))     // reordering allowed for datagrams
streams: never dropped; chunk released at max(prev_due, now + delay + jitter draw)
armed: from the first GGPO datagram on that link (bridge), from synchronisation (GGPO test)
```

The impairment is applied at the **origin** bridge per destination seat, so a relayed guest-to-guest path is
impaired once.

Probes (I3 kind 4, DELAY) are decided by the GGPO-class rule of their link from their own per-link counter, with link
id L + 128 (streams use L + 64), so they change none of the datagram or stream draws; they do not arm a link and are
not in STATS. They are bridge-only and not in the golden vector.

### I8. Sidecar line protocol v2 (over EmberNet lines, ordered per sender)

| Line | When | Meaning |
|---|---|---|
| `bslots <n> <mask>` | at the first System::Update of a GGPO online battle | n = this machine's online-battle counter; mask (hex) = local human slots = `D+0x4C & D+0x50` as the original reset computed them (0 = spectator) |
| `bend <n>` | battle System gone / Finish of the match | clears this sender's bslots |
| `sum <key> <frame> <checksum>` | as today (final after `kFinalLag`) | `key = <ggpoHostSeat>.<host's n>`; compared with every other playing/spectating member |
| `bdone <key> <frame>` | TEARDOWN (2026-11-09): once, when the battle's result is final on this member: the first frame D whose saved (spectator: played) state counts the match as played is final at frame E = D + `kFinalLag`, the same E on every member | the sender has simulated frames 0..E-1 under GGPO and simulates no more (the outro runs locally, its sums up to D are final). Past E its session keeps adding zero input and advancing GGPO frames without simulating (a fighter; a spectator adds no input and only idles; a frame GGPO refuses is skipped, not held), so an older peer can keep playing its outro, until every other plan member said `bdone` (same key) or is gone; then it closes quietly. No timer beats a member still there (TEARDOWN2, 2026-11-09): a member its GGPO session talks to directly (the other fighters; on the GGPO host its spectators) is waited for while GGPO hears it, and let go 10 s after GGPO's connection-interrupted for it (GGPO's own 10 s disconnect, from the same silence, normally comes first and makes it gone); a member it has no GGPO link to is let go 10 s after the stop, and so is a spectator's host (GGPO's spectator backend never reports its host interrupted; the host's `bdone` always comes before the spectator's stop, since it plays the host's confirmed frames); a member whose `bend` for this battle came (its System is gone) is gone; 60 s after the stop ends any wait, the backstop for a System that does not end. The real bound is this machine's own battle System: when it ends, the session closes whatever is still waited for (`net: online battle <n>: GGPO session closed with the battle, before every member passed the result`), so the wait helps a member that lags by less than the local outro; the System is not held alive for a later member (that would move the result screen). A GGPO disconnect after the sender's stop is logged `net: seat <s> left after the result`, not as a lost peer. Mixed builds: an older sidecar ignores the line; a newer one waits for an older peer while GGPO hears it (it closes when its System ends and says `bend`, which lets it go; else GGPO's disconnect timeout; 60 s at most), running the outro locally meanwhile (`net/BattleTeardown.hxx`). The older one plays its outro on the newer ones' zero input and closes when its System ends. Leftover case, bounded: if the newer side closes first (at its own end, or the grace or the 60 s bound), the older one still waits GGPO's 10 s disconnect timeout and shows the disconnect notice, the same as old-with-old. No bytes change (no new GGPO input size, the 45 s sync timeout and the keepalives as before) |
| `bcancel <n> <why>` | ROLLBACK-ONLY (2026-11-09): once, when this machine finds that its battle n (as in its `bslots`) cannot run on GGPO: no seat (no line then: nothing can be sent), an invalid plan (`plan`; `member` when a member was left out at the timeout, a fighter without rollback or an older build), no layout (`layout`) or a session GGPO refused (`session`). `why` = `seat|plan|member|layout|session` | the battle is cancelled for every member: an online battle never runs on the game's own netcode. A receiver whose newest `bslots` from that sender is battle n cancels its own battle too (no echo), closes its session if it opened, ends the battle as a no contest (`online::EndBattleNoContest`) and goes back to the lobby; the sender's `bend` (its System gone) clears it. The first reason stays. Mixed builds: an older sidecar ignores the line (monostate) and holds at FIGHT until GGPO's disconnect timeout, as it would for a member gone |
| `lobby open` | FLOW (2026-11-08): the room host's sidecar, once its auto lobby is open (`EndlessBattle Launch Init`), to every other member, and again to each member that comes up later | a guest's auto lobby searches only after its room host (seat 0) said it; forgotten when seat 0 goes down or the room is left. Not said once the host has left its lobby (`EndlessBattle Transit Prev`, or a row of ONLINE BATTLE, LIVE BATTLE or the main menu: LeftLobby); a guest told before keeps it (no retraction line). Mixed builds: an older sidecar ignores the line (BattleNet's ParseLine gives monostate); a newer guest with an older host never hears it, waits in ONLINE BATTLE (`lobby: Online Battle menu: waiting for the room host's lobby`), gives up after kGuestMenuMs (180 s), and the menu is the player's own throughout (OnMenuPoll returns None, so a manual Search works). No other bytes change |
| `lobby player <id>` | 2V2 (2026-11-10): every member's sidecar, once its player in the Endless lobby's session is known (Session_XLive vf12's Player_XLive, its id at +4: the id the lobby's matchup and queue carry), to every other member, again when it changes and to each member that comes up later; `<id>` 1 to 8 hex digits (`LobbyPlayerLine`, 8 lowercase) | the room's pairing (`LobbyPairing.hxx`): the room host's queue fill puts the room's next pair (2v2: its two teams) in the lobby's matchup by these ids, and a 2v2 point forms its team with its partner's. Forgotten when the member's seat goes down. Mixed builds: an older sidecar ignores it (monostate) and never says it, so a room host without a fighter's id leaves the pairing to the game's queue (`lobby: pairing: queue fill ... stands (seat <s> has not said its player id)`), as before 2V2. No other bytes change |
| `lobby here` / `lobby away` | ROOM-BATTLE (2026-11-09): every member's sidecar, when it comes onto the Endless lobby's screen (`EndlessBattle Launch Init`, or back after a battle: `EB_Battle Transit Next`) and when it leaves it (an `EB_Lobby Transit` row to the select or the versus, or out of the lobby), to every other member; `here` again to each member that comes up later | a room match's fighters press the lobby's Ready only once every member of the match is on the lobby screen (`room/RoomBattle.hxx`): one missing from the battle would leave its plan invalid (`member`). Forgotten when the member's seat goes down. Mixed builds: an older sidecar ignores both (monostate) and never says them, so a newer fighter with an older member in the match waits until the room match fails (`no battle came within 4 minutes`). No other bytes change |

The battle plan (`PL` SlotMap):
- It is ready when every up member other than self has sent a `bslots` newer than its last `bend`, or 5 s
  after local detection. Members missing then are excluded and logged as `net: member <s> missing from
  battle plan`.
- Fighting machines are the members with a nonzero mask. The masks must be disjoint, their union must equal
  `D+0x4C`, and each mask may have at most 2 bits. Otherwise the line is `net: battle plan invalid <why>` (a test
  failure).
- GGPO `player_num` order: the machines sorted by their lowest slot. GGPO host = player 1. Spectators = members
  with mask 0. The host adds them as `GGPO_PLAYERTYPE_SPECTATOR` at `127.0.0.1:B+10+seat` before synchronising;
  a spectator calls `ggpo_start_spectating(N, 4, B+9, "127.0.0.1", B+10+hostSeat)`.
- Pads: the machine input is `lo16 = pad(lowest owned slot)`, `hi16 = pad(second slot)`. After
  `synchronize_input`, the slot pads are rebuilt from the plan into `g_ggpoPads[0..3]`.

### I9. Director override (BATTLE_INPUT §7.1, Community addresses)

- `inputRoundReset` **0x823040** (stdcall D, key; ret 8). It is active when D+0x10 is set and EmberNet is present
  (ROLLBACK-ONLY, 2026-11-09: no switch; every online battle under Ember's xlive runs on GGPO, or is cancelled).
  - Pre: `wasSpectator = D+0x14; D+0x14 = 0`.
  - Post: `localHumans = D+0x4C & D+0x50; D+0x50 = (1 << D+0x28) - 1; D+0x54 = 0; *(u32*)(D+0x94 + 4*key) = D+0x4C`.
- `inputMessage` **0x823600** (stdcall D, msg; ret 8). Post: if active and `D+0x88 == 2`, set it to 1.
- `inputStreamWrite` 0x822710: not hooked in M3 unless open question BATTLE_INPUT Q5 shows duplicates.
- The director is found by vftable **0xE39FBC** in the System's director map; `D = *(dir + 0x54)`.

### I10. Log contract (the e2e verdict parses these; formats are exact)

- **sidecar**
  - wall clock (B165, Beta 14; `LogStamp.hxx`): `time: <yyyy-mm-dd hh:mm:ss.mmm> UTC`, a line of its own before the next
    line once a second or more has passed since the last stamp (the first line gets one). The other lines keep their
    exact formats (the verdict and the scripts anchor them at the line's start); a host's and a guest's logs line up
    by the stamps.
  - DllMain:
    - `sidecar: multi-instance: built in|patched (13d7)|unknown bytes, not patched`
    - `sidecar: spectator round fix: built in|patched (13d7)|unknown bytes, not patched` (Community only; Beta 14,
      for the Complete PC Fix's unpacked 13d70093)
    - `sidecar: console colours: added 16 (table 56 rows)`, or why not (`not ported to the Steam build`, `... holds
      other bytes: none added`, ...) (Community only; Beta 14, ADDRESSES.md "COLOURS")
    - the PS3/Vita guest characters (GUESTS, Beta 14, `Guests.hxx`), one line per feature: `sidecar: guests: <feature>
      on (<codes>, <n> sites)` or `sidecar: guests: <feature> off (0x<va> holds other bytes: nothing written|0x<va> could
      not be made writable: put back|...)`; or once `sidecar: guests: off (not ported to the <build> build|SFXT_GUESTS=0|no
      guest's data in the game folder or the patch|the sidecar's hooks did not go in: every guest feature is put back|...)`
      (Community only; the last one when the sidecar's main hook commit fails after Apply, `guests::Withdraw`, because
      Mega Man's and Pac-Man's files load through its IntegrityHook). The room fingerprint ends in
      `;guests=on|off` (off too when a feature did not go in: Apply puts every other one back; `on-nobones` under the lab's `SFXT_GUEST_BONES=0`); it is part of the room
      version, so peers that differ there are refused like any other data difference (the boards' text, DataAdvice:
      "Different game data or Ember settings (game version, files, voice language or guest characters): ..."; only the
      legacy room, which sees the whole fingerprint, says "Different Ember build: guest characters"). The room protocol stays 4. Lab switches:
      `SFXT_GUEST_BONES=0` (no Pac-Man bone fill-in), `SFXT_GUEST_CACHE=0` (no resource cache bytes)
    - `sidecar: save xuid: offline (patched)|online (SFXT_SAVE_XUID)|unknown bytes`
    - `sidecar: data dir <path>`
  - online item and room:
    - `online: native item (xlive Ember v<k>)|room overlay item`
    - `online: seat <s> gen <g> ina <a.b.c.d>`
    - `online: room ticket <t>`
  - flow: `flow: <state> <kind> <message>` (consecutive duplicates dropped)
  - battles:
    - `e2e: director slots <n> types <t0,t1,t2,t3> local 0x<m> online <0|1> spectator <0|1>`
    - `e2e: battle <n> start: members <k> machines <seats> spectators <seats> delay <d> netcode ggpo` (always `ggpo`
      since ROLLBACK-ONLY; the verdict fails any other token)
    - `net: online battle <n> cancelled (<notice>): the battle ends for every member, back to the lobby (<why>, found
      here|seat <s> cancelled it; never on the game's own netcode)` and `input: no contest: battle System <p> decided with
      no winner, its scene left (...)` (ROLLBACK-ONLY; the verdict fails a cancelled battle)
    - `e2e: battle <n> over: frames <F> rounds <a>-<b> winner <0|1|-1>`
    - `e2e: battle <n> summary {"rollbacks":R,"deepest":D,"replayed":P,"held":H,"refused":X,"finals":C,"desync":-1|F,"slowest_ms":S,"ch3_inputs":I}`
  - (removed by ROLLBACK-ONLY, 2026-11-09: the native netcode's `net: native round <k> frame <f> checksum <c>` lines;
    no online battle runs on the native netcode any more, and the GGPO `sum` lines check every rollback battle)
  - kept unchanged: the existing `net:`, `DESYNC:` and `ggpo:` lines (TEST_PLAN §1.5)
  - GGPO finals and scenes (VERDICT, 2026-11-09; as built by SC2, now read by the verdict): `net: final sum <key>
    <frame> <checksum> (<R> rollbacks)` (the I8 `sum` line as sent, on Fight frames only) and `scene: frame <f> ->
    <class> (...)` (each scene change at GGPO frame f; a line after a rollback replaces the later ones). The finals
    coverage of TEST_PLAN §4.3 counts the Fight frames from the scene lines. The summary's `ch3_inputs` stays -1;
    the verdict takes D21 from xlive's `traffic` count.
  - room to lobby (FLOW): `lobby: armed as host|guest: ...` · `lobby: main menu: LIVE Battle (...)` ·
    `lobby: NetworkMode Init takes NM_OnlineBattle's row: ...` · `lobby: Online Battle menu: Create Endless lobby ...` |
    `Search Endless ...` | `joining result 1 of <n>` · `lobby: in the Endless lobby as host|guest, <x> s after the room` ·
    `lobby: gave up at <stage>: <why>` · `lobby: the host left the Endless lobby (<state> <kind> <message>): ...`  (the e2e
    verdict waits for `lobby: in the Endless lobby`). HOOKS: `lobby: armed as ...` ends `(entry hooks|flow)`, and
    `lobby: entry hooks|flow (SFXT_LOBBY=<value>|unset)` once; the direct entry's `lobby: hooks: host: Create Endless ...`
    · `lobby: hooks: call Game_XLive vf2 create (C 0x7BC340, this <p>, team <0|1>): <criteria>` · `lobby: hooks:
    Game_XLive vf2 -> <r> (busy <b>, session state <s>)` · `lobby: hooks: host: session state <a> -> <b>` · `lobby:
    hooks: host: root launch Invitation (on to EB_Lobby)` · `lobby: hooks: call root abort|Launch ...` · `lobby: hooks:
    host: Game Launch Invitation takes Invitation Transit EndlessBattle's row` · `lobby: hooks: guest: xlive posted the
    room host's invite ...` · `lobby: hooks: EmberNet_AcceptRoomInvite -> <1|0|-1|-2>` · `lobby: hooks: guest: the
    game took the invite (...)` · `lobby: hooks: fallback at <phase>: <why>` and `lobby: hooks: <why>: FLOW walks the
    menus instead` · `lobby: hooks: gave up at <phase>: <why>` · `lobby: Ready for the room's match (Session_XLive vf26,
    ask <k>): sent|already ready|the lobby is not running yet|<why>`
  - the room's pairing (2V2, `LobbyPairing.hxx`): `lobby: pairing: this machine is player <id8> in the lobby's session
    (told the room)` · `lobby: pairing: seat <s> is player <id8> in the lobby's session` · `lobby: pairing: the room's
    match is 1v1 seats <a> vs <b>|2v2 seats <a>+<c> vs <b>+<d>[ (this machine pairs it)]` · `lobby: pairing: queue fill
    <matchup> -> the room's <matchup>` | `... stands (<why>)` · `lobby: pairing: the lobby's matchup is the room's
    <matchup>` · `lobby: pairing: the lobby's matchup <m> is not the room's <m>: player <id8> to the back of the queue, so
    the queue fill runs again` · `lobby: pairing: Form Team with seat <s> (player <id8>), the room's partner` · `lobby:
    pairing: Form Team (LobbyEvent IListener vf10, ...) -> <r> ...` · `lobby: pairing: Yes on the team box (handle 0x<h>,
    try <n>): the room's point (seat <s>, player <id8>) asks for this team (the box's default: Yes|No|unread)` · `lobby:
    pairing: Yes on the box (handle 0x<h>, type 0x<t>, default button <d>): answer +0x54 = 0, close C 0x9DF830 (state
    <n>)` · `lobby: pairing: the team request was refused (ID_DLG_NOB_0208, refusal <n>): seat <s> (player <id8>) answered
    No (msg 9 with -1, 0xAA9CB0...)|left the lobby (0xAA9D60)` · `lobby: pairing: OK on the team box (handle 0x<h>, press <n>): the request was not taken` ·
    `lobby: pairing: the team box (handle 0x<h>) is still up after 3 tries: left to the player` · `lobby: pairing:
    FAILED: seat <s> (player <id8>) refused the team <n> times: the 2v2 cannot start ...` (the third refusal) ·
    `lobby: pairing: FAILED: Yes to the room's point (seat <s>, player <id8>) 10 s ago and still no team ...` · `lobby: pairing: team with seat <s> (player <id8>) formed` · `lobby: pairing: the lobby's
    matchup <m> is the room's two teams: Ready`; a matchup is `{<id8>|-,<id8>|-} vs {<id8>|-,<id8>|-}`. The room's start:
    `room: match <n> starts (1v1|2v2, <k> machines, <w> watching): fighters <seats>, watchers <seats>|-`;
    the first match of a room with `SFXT_ROOM_MEMBERS=<n>` (I11, 2V2-FIX: the e2e harness sets the instance count) waits
    for seats 0..n-1 to be up and in the room: `room: settled: the <n> members the room expects are in it, after <s> s` or,
    after 60 s, `room: not settled after 60 s: starting without seat(s) <seats> (expected <n> members, SFXT_ROOM_MEMBERS)`
  - computer rank (FLOW): `online: computer rank <old> -> <new> (not benchmarked|SFXT_BENCH_RANK)`
  - notices (UNLOCK, `NOTICES.md`): `dialog: <id>` for every dialog the game opens (with or without fast boot) ·
    `menu: the main menu takes input, <x> s after the start (dialogs since the last main menu: <ids>|none)` ·
    `notice: <id> (<what>, type 0x<t>): OK|No|closes by itself|left to the player` · `notice: press <hex>` ·
    `notice: <id> is still up after 3 presses: left to the player`
  - documents (UNLOCK): DllMain `sidecar: documents <path>|player` (`player ...(why)` when SFXT_DOCUMENTS=instance
    could not be applied)
  - slow battle frames (HITCH, `net/FrameProfile.hxx`): a battle frame (from one battle System::Update's start to the
    next's) or its update that took `SFXT_HITCH_MS` or longer:
    `hitch: battle <b> frame <f> update <k> scene <s>: update <u> ms, frame <t> ms, mostly <part> <ms> ms; update: sim <ms>
    resim <ms> (<n> frames) save <ms> load <ms> ggpo-idle <ms> ggpo-input <ms> sound <ms> link <ms> log <ms> dump <ms>
    rest <ms>; between: overlay <ms> present <ms> limiter <ms> rest <ms>[; <n> more slow frames not logged]`
    (b = the online battle, 0 none; f = the GGPO frame, -1 none; k = the System's updates; s = the flow scene's class).
    Each part counts its own time only (a resim inside ggpo_idle is the resim's); a part's figure is its whole frame's,
    the two rests are what no part covered in the update and between updates. The first 20 per battle System, then one
    every 2 s. `log: <n> lines dropped (the log's disk did not keep up)` when the log's queue (32 MiB) was full.
  - reports (CR, 2026-11-10; not parsed by the verdict): `reports: crashes and problems go to Bugsink (<release>, commit
    <c>, run <id>)` | `reports: off (...)` once; `crash: <kind>: <text>` before a report with a dump (pure virtual call,
    abort, out of memory, ggpo assertion, CRT invalid parameter); `crash: xlive misuse: GetProcAddress(xlive.dll,
    ordinal <n>|"<name>"): ...`; `reports: <kind>: <text>` for xlive.dll's misuse reports; `reports: sending <kind> from
    <process> (with its dump|a note)` for what waited in `reports\pending`; `bridge: exited with <code>`; `reports:
    self-test <kind>` (SFXT_CRASH_TEST).
- **xlive** (`<data>\xlive.log`, the last run's kept as `xlive.prev.log` for the crash report; CR), one line per
  online-ordinal call: `[<ms>] xlive: <Name> <args> -> <ret>`. An I or S export that answers an invalid-argument result
  (87, E_INVALIDARG, E_POINTER) also logs `[<ms>] xlive: misuse <Name> (ordinal <n>) -> 0x<ret>` the first time for that
  export (CR, `src/xlive/core/Crash.hxx`), and the sidecar reports it. The
  args are fixed for the lines tests wait on:
  - `XSessionCreate flags 0x%08x public %u private %u host %d`
  - `XSessionModify flags 0x%08x public %u private %u`
  - `XSessionJoinRemote count %u`
  - `XSessionStart`
  - `XSessionEnd`
  - `XSessionSearchEx proc %u results %u`
  - `XNetGetTitleXnAddr -> 0x%x`
  - `XLiveInitializeEx`

  Socket and select calls are summarised every 10 s as `xlive: traffic tcp_tx %u tcp_rx %u vdp_tx %u vdp_rx %u
  ch3_inputs %u`. Link events are logged as `xlive: link up|down|seat <s> <g>`. The counts run over the process; the
  e2e verdict reads the last `ch3_inputs` as the run's ch3 kind-1 records (D21).

### I11. Environment variables (all instances; the launcher reads `sfxt.env` beside it, as now)

| Var | Default | Read by |
|---|---|---|
| `SFXT_DATA_DIR` | `%APPDATA%\sfxt` | sidecar, launcher, xlive (logs, press.txt, state dumps) |
| `SFXT_INSTANCE`, `SFXT_NAME`, `SFXT_XUID` | unset | xlive identity (I1). `SFXT_INSTANCE` set also means several games on this PC are meant (the e2e harness); unset, the launcher and the drop-in start no second game while one is starting or running (`src/xlive/core/OneGame.hxx`, the session mutex `Local\SfxtEmberOneGame`, held by the start and by the sidecar: a player's games share the data folder and port base, and the wrong one's xlive takes the room's bridge) |
| `SFXT_BRIDGE_PORT` (B), `SFXT_LINK_PORT` (L) | 17000, B | xlive, sidecar, bridge args |
| `SFXT_ROOM` | unset | sidecar at boot: `host`, `join:<ticket\|code>`, `hub` (spawn nothing; hub is external) |
| `SFXT_BRIDGE_ARGS` | unset | extra args for the spawned bridge (`--local`) |
| `SFXT_SHORT_SERVICE` | `https://ember.fraccie.be/s/v1/` | read by the bridge only (short.rs): its short code service. The bridge tests (tests/common, tests/legacy.rs) and e2e `machines` scenarios set it to `http://127.0.0.1:9/s/v1/`, nothing listening, so their hosts print `CODE-ERROR short_unavailable` and keep retrying; only mesh.rs `public_star` uses the real one (its last guest joins by the code). short.rs's unit tests pass their loopback stand-in directly |
| `SFXT_BRIDGE_LOG` | 0 | sidecar: a number other than 0 tees the spawned bridge's stdout to `<data>\bridge.log` (e2e harness; SC2) |
| `SFXT_SEAT` | unset | xlive HELLO.requestedSeat (hub only); with `SFXT_ROOM=hub` the sidecar also arms FLOW from it (seat 0 the room host, any other a guest; TESTPC4, 2026-11-09), so hub instances walk to the Endless lobby as bridge ones do |
| `SFXT_IMPAIR`, `SFXT_IMPAIR_SEED` | unset | passed to the bridge as `--impair`/`--seed` |
| `SFXT_NATIVE_ONLINE` | 1 with Ember xlive | Match.cxx online item |
| `SFXT_AUTO_LOBBY` | 1 | FLOW: after a native room is hosted or joined, the sidecar takes the player on to the Endless lobby; `0` leaves the walk to the player (or an e2e flow's presses) |
| `SFXT_LOBBY` | `hooks` | sidecar (HOOKS, 2026-11-10): how a seated room member enters the room host's Endless lobby once `SFXT_AUTO_LOBBY` takes it there. `hooks` (unset, or any value but `flow`): direct game calls, no menu presses (the host's create and root launch, a guest's invite: `LobbyHooks.hxx`), the room's Ready through the session's own vf26; each falls back to FLOW's walk while the main menu is still up. `flow`: FLOW's walk through the menus and the lobby menu's Ready, as before, for the real runs to compare. A build without the HOOKS addresses walks. To be removed once the runs prove the hooks |
| `SFXT_SHELL` | `sfxt` | sidecar (SFXT-SHELL, 2026-11-15): which interface `RoomOverlay::DrawNative` draws on the V2 kit. `sfxt` (unset, or any value but `sf4`): SFxT's own screens (`src/sfxt/ui/shell/`), the default since Beta 12 (owner's parity call after the DEV–Deck public-room runs, 2026-11-16). `sf4`: SF4 Ember's ApplicationShell through the EMBER-UI glue, the way back. The variable and the glue are removed once the field runs prove the custom shell |
| `SFXT_TRACE_CREATE` | unset | sidecar (HOOKS): a value other than empty or `0` detours Game_XLive vf2 (C 0x7BC340) and logs every create's 84-byte criteria, hex and the known fields (`lobby: trace: Game_XLive vf2 create (the game's\|hooks, this <p>): <hex> \| ranked .. max <m> private <p>`), the menu's own create included; with `SFXT_LOBBY=flow` (the `lobby-pc` scenario) that settles LOBBY_HOOKS open question 1 |
| `SFXT_ROOM_AUTO_READY` | unset | sidecar (ROOM-BATTLE): a value other than 0 makes this machine's seat in the Ember room Ready whenever the room waits in its lobby (after each match too), so the room's host starts every next match by itself; the e2e room scenarios (testpc-2/3/4) set it. A player readies on the room board instead |
| `SFXT_ROOM_MEMBERS` | unset | sidecar (2V2-FIX, 2026-11-10): `<n>` (2..kMaxMembers): a boot room this machine hosts starts its first match only once seats 0..n-1 are up on the bridge and in the room, or 60 s after it opened (then without the missing ones, logged). The e2e harness sets it to the instance count. Unset: as before (only members already up are waited for) |
| `SFXT_LINK_DELAY_MS` | unset | xlive (BETA3, 2026-11-10): `<ms>` (1..600000): the first link attempt waits that long, so the seat (and the XNADDR) comes after the game's boot as for a player who boots, then opens a room. Tests only (the e2e harness, `-ExtraEnv`) |
| `SFXT_TEST_ROUNDS`, `SFXT_TEST_TIMER` | unset | sidecar (E2E-QUICK, 2026-11-11): the room host's direct create (HOOKS, `lobby::ApplyTestRules`) sets the Endless criteria's rounds ([3], ctx 4: 1/3/5/7) and timer ([2], ctx 3: 30/60/99 s), each taken up to the next value the game has; the battle reads them from the session's copy on every member (C 0xA7A2D0, 0xA9A2D0; ADDRESSES "HOOKS"). Logs `lobby: test rules (SFXT_TEST_ROUNDS/SFXT_TEST_TIMER): rounds <n> ([3] ctx4 <old> -> <i>) timer <s> s ([2] ctx3 <old> -> <i>)`. FLOW's walk (the menu's own create) is not changed. Tests only (matrix.json env: 1 round, 30 s) |
| `SFXT_LOBBY_PAIRING` | 1 | sidecar (2V2, 2026-11-10): `0` leaves the Endless lobby's pairing to the game's queue (no `lobby player` line, no queue fill detour, no Form Team; the room's Ready alone picks the pair, as ROOM-BATTLE did). Any other value or unset: the room pairs it (`LobbyPairing.hxx`), on a build with the 2V2 columns |
| `SFXT_ROOM_MODE` | unset | sidecar (2V2): `2v2` makes a boot room (SFXT_ROOM) this machine hosts a 2v2 table from its start; the e2e scenario testpc-4-2v2 sets it. A room the player creates takes the Create panel's rules |
| `SFXT_BOT_IDLE` | unset | sidecar (2V2, e2e): a comma list of this machine's online battle numbers in which its bot (SFXT_BOT) stands still, so its fighter loses them (`net/BotIdle.hxx`); the scenario testpc-3-challenger sets it per seat (matrix `envBySeat`) |
| `SFXT_BENCH_RANK` | unset | a rank 1..5 written at the first main menu; unset, a never benchmarked game (rank 0) gets 1 "A" only with Ember's native online (Ember xlive and `SFXT_NATIVE_ONLINE` not 0; FLOW); on the game's own xlive (`SFXT_XLIVE=game`) it keeps 0 |
| (`SFXT_ONLINE_ROLLBACK`) | removed (ROLLBACK-ONLY, 2026-11-09) | no switch: the director override and GGPO are on for every online battle under Ember's xlive; a battle whose session cannot open is cancelled. The variable is ignored if set |
| `SFXT_GUESTS` | 1 | sidecar (GUESTS, Beta 14): `0` leaves the PS3/Vita guest characters as the exe has them (no patch, `sidecar: guests: off (SFXT_GUESTS=0)`): the `guests=off` peer of the tests. Any other value or unset: Community builds make the guests whose data is there playable (`Guests.hxx`) |
| `SFXT_SAVE_XUID` | `offline` | `online` leaves 0x7F92F9 unpatched (separate save per XUID; e2e instances before UNLOCK) |
| `SFXT_DOCUMENTS` | unset | sidecar (UNLOCK): `instance` answers SHGetFolderPath(CSIDL_PERSONAL) with `<SFXT_DATA_DIR>\documents`, the game's save, config.ini and input.ini root (SAVES.md recipe A); the e2e harness sets it and seeds the folder |
| `SFXT_XLIVE` | `ember` | launcher: `game` = do not redirect the import (load the game folder's xlive.dll) |
| `SFXT_LAUNCHED` | set by the launcher (`1`) | xlive (DROPIN, 2026-11-10): the launcher sets it for the game it starts, whose sidecar it injects; Ember's xlive.dll then ignores an `ember.ini` beside it (no drop-in start). Unset with an `ember.ini` beside xlive.dll, the drop-in start loads `<EmberDir>\SfxtSidecar.dll` itself (`docs/guides/PORTABLE.md`) |
| `SFXT_PRESS`, `SFXT_BOT`, `SFXT_DELAY`, `SFXT_PAD_LOG` | as now | press.txt moves to `SFXT_DATA_DIR`; the bot feeds local slots |
| `SFXT_NET_WINDOW` | unset | sidecar (B165, Beta 14): `1` shows the F9 "SFxT Netplay" window's own test match controls (Portable, Host, Join, the phase-1 room). Unset, the window shows the match's figures only: its Host and Join started a bridge beside the room's (a seated player dropped out of the room, a host spawn lost the port race to this PC's guest bridge: SFXT-9 AddrInUse) and skipped the room's build check |
| `SFXT_SOUND_LOG` | unset | sidecar: any value logs every battle-sound Play and Stop (`sound: play real\|stub\|stub-resim\|synced\|dropped\|kept ...`; AUDIO; `kept`: an announcer call the scene flow made again after a rollback while the first still plays, answered with the first one's handle), each with the netplay frame, plus a line per rollback (`sound: restore frame N`), per real sound (`sound: real H follows stub ...`, `... stopped playing after N frames`) and per battle (`sound: battle`); `scripts\e2e\Measure-Sounds.ps1 -Log <sfxt.log>` counts from them the sounds never heard, off their frame, taken back and cut short. In a battle the sidecar does not step (offline) it logs how long each of the game's own sounds played (`sound: native H (cat a b) stopped playing after N frames of L ms`), the baseline for the netplay lines (`Measure-Sounds.ps1` does not read them), and with the value `baseline` the bot is on both pads of that battle |
| `SFXT_SOUND_HOLD` | unset | sidecar, a trial: a netplay sound starts only once the frame that plays it is confirmed (no rollback can take it back), that far into its cue; no sound is heard for a prediction that was wrong, and each sound loses its first frames (about the one-way delay) |
| `SFXT_SOUND_START_MS` | unset | sidecar, test only: every sound of an offline battle starts this many ms into its cue (the proof of the start time a late netplay sound uses: with `SFXT_SOUND_LOG=baseline` each `native` line is that much shorter) |
| `SFXT_HITCH_MS` | 50 | sidecar (HITCH): a battle frame or update this long or longer gets a `hitch:` line (I10); `0` turns the timers off |
| `SFXT_REPORTS` | 1 | sidecar (CR): `0` sends no report (so does a file `sfxt-ember-no-reports.txt` in the data dir or `%APPDATA%\sfxt`) |
| `SFXT_REPORTS_DSN` | Bugsink project 3 | sidecar (CR): where reports go; the crash tests point it at their local sink |
| `SFXT_REPORTS_DEBUG` | unset | sidecar: `1` turns on the Sentry SDK's own log (stderr) |
| `SFXT_REPORTS_PENDING` | set by the sidecar | the bridge's panic hook (CR): the folder its dump and note go to (`<data dir>\reports\pending`); unset, the bridge works it out from `SFXT_DATA_DIR`/`APPDATA` |
| `SFXT_CRASH_TEST` | unset | CR self-test, one kind per start, each through the path the real problem takes, then the process ends: sidecar `access` (or `1`), `stack`, `purecall`, `invalid-parameter`, `abort`, `terminate`, `oom`, `hang`, `ggpo-assert`, `desync`, `xlive-misuse`, `xlive-ordinal`, `bridge-panic`, `bridge-exit` (it runs the bridge with the kind, which the bridge itself reads), `pending` (sends `reports\pending` only); launcher `launcher`. No expiry check runs with it. `tests/reports` runs every kind against a local sink |
| `SFXT_CRASH_TEST_BRIDGE` | `sfxt-bridge.exe` beside the sidecar | the bridge kinds' bridge (tests: the build's) |

---

### I12. Room lines v1 (ROOM, PIVOT_SF4_STYLE, 2026-11-09; `src/sfxt/room/RoomProtocol.hxx`, golden `tests/data/room-golden.txt`)

The Ember room (`room::Authority`, host-authoritative, the host is seat 0) over EmberNet lines (I6, I2 `0x30 LINE`),
ordered per sender, on the same channel as I8. Every line starts `room <version> `; a reader hands any other line to
the channel's other readers (`room::Client::OnLine` returns false).

| Line | Dir | Meaning |
|---|---|---|
| `room 1 hello <fp> <name>` | guest → seat 0 | once seated with seat 0 up, and again until the host's state lists it (on a host state without it, or when its own seat comes back as another generation under the same host; never on a timer): game data fingerprint and name, percent-encoded. The host ignores a hello from a seat it has joined |
| `room 1 pick <f> <f>` | guest → seat 0 | its picks, point then partner, `<CODE>/<costume>/<colour>` (2v2 plays the point) |
| `room 1 ready 0\|1 <delay>` | guest → seat 0 | ready flag (seated members only) and delay choice, 0 Auto, 1..8 |
| `room 1 role play\|watch` | guest → seat 0 | in the line, or only watching |
| `room 1 over <match> side1\|side2\|draw\|abandoned` | fighter → seat 0 | how its battle ended; the first fighter's report counts |
| `room 1 over <match> failed <why>` | fighter → seat 0 | its session could not open (no fallback): why, printable ASCII of at most 64 bytes (`room::kMaxWhyBytes`), percent-encoded. The match counts for no one: score, records, seats and line stay, the ready flags clear, the id stays used |
| `room 1 state rev=.. mode=.. rounds=.. timer=.. stage=.. delay=.. rotation=.. firstto=.. listed=.. phase=.. matches=.. score=.. seats=.. line=.. last=.. match=.. m=..` | seat 0 → all | the whole room after every change (at most one per sidecar frame); keys in this order, one `m=` per member |
| `room <v> refuse version` | seat 0 → one | that guest's lines are another version: it is not let in |

- Frozen for every later version: the `room <n> ` prefix and `room <n> refuse version`. A host answers a guest line of
  another version with its refuse (once per member generation); a guest that hears a host line of another version,
  or the refuse, closes its room ("the host runs room version N, this game M: update both"). Older sidecars without
  the room (I8 only) ignore the lines (`ParseLine` gives monostate): a newer guest of such a host has no state; after
  `room::kHelloWaitMs` (10 s) from its hello its screen says "No answer from the host's room: its Ember may be older;
  update both." and it keeps waiting (not closed: a host sidecar that is loading or in a battle reads lines late).
- `match=<id>,<stage>,<slot0>..<slot3>,<spectators>`: slot `<member>:<fighter>` (slots as Match.cxx: side 1 point,
  partner, side 2 point, partner; 1v1 P1 owns 0-1 and P2 2-3, 2v2 P1 0, P3 1, P2 2, P4 3); the machines and their I8
  masks follow from the slots (`room::MachinesOf`, by lowest slot = GGPO player order); spectators are every member
  on the host's game data that does not fight, frozen at the start. A member on other game data neither plays nor
  watches. A fighter's delay cannot change while it plays (the Authority refuses its `ready`), since guests rebuild the
  machines from the members' delays.
- `last=<match>:<outcome>:<winners>`, winners `<id>.<id>` or `-`; a `failed` result alone has a fourth part, its
  percent-encoded reason (`last=3:failed:-:no%20route`), and no winners.
- Every machine sees `room::Event::Start` with the match description when a state first names the match; the START
  package forces it (picks, stage, rules, slots per machine, spectators). A fighter leaving mid-match abandons it.
- 2V2 (2026-11-10, no bytes change): the host starts a full, ready table only once every member up on the bridge is in
  the room, or `room::kHelloWaitMs` after it came up (an Ember without the room lines never says hello), so a member
  still saying hello watches the match instead of being left out of its frozen spectators (`ember::Online::Pump`).
---

I12 on SF4 Ember's UI (EMBER-UI, 2026-11-09): the picks are the game's own select's (the online battle's), so until
the netcode side hands them to the room each machine sends a team of its own seat (`ember::Online` SeatPick) and a
2v2 side never has one fighter twice. The room lines are routed by `lobby::OnLine` (both of the sidecar's line pumps
call it for every line): `roomlink::OnLine` takes the room's first.

## 3. Work packages

Legend: **Game** = needs the game running (an interactive desktop, the install at `D:\GAMES\Street Fighter X Tekken
PC Fix v1.1\Street Fighter X Tekken`, never modified). Every package runs `scripts/build.ps1` green before it
merges. C++ is x86 (the game is 32-bit). Tests are registered via `tests/<area>/<name>.cmake` with
`sf4e_add_unit_test` and labels from D16.

### Wave 1 (no dependencies; run in parallel)

#### S0: Scaffold and frozen headers
- **Files.** Change: `CMakeLists.txt` (the only package that ever edits it), `.github/workflows/ci.yml` (Test
  step).
- Create:
  - `cmake/sfxt_00_xlive_core.cmake`
  - `tests/CMakeLists.txt`
  - `tests/support/test_support.hxx`
  - `tests/xlive/{fake_transport.hxx, core.cmake, link_protocol_test.cxx, members_test.cxx}`
  - `tests/data/link-golden.json`
  - `src/xlive/include/{XliveTypes.hxx, EmberNet.h}`
  - `src/xlive/core/{ITransport.hxx, LinkProtocol.hxx, LinkProtocol.cxx, Context.hxx, Context.cxx, Members.hxx,
    Members.cxx, Api.hxx, Log.hxx, Log.cxx}`
  - `scripts/test.ps1`
- **What.**
  - `CMakeLists.txt` end: `file(GLOB SFXT_MODULES CONFIGURE_DEPENDS cmake/sfxt_*.cmake)` and include each,
    sorted; `option(SFXT_BUILD_TESTS "SFxT tests" OFF)`; `if(SFXT_BUILD_TESTS) enable_testing()
    add_subdirectory(tests)`.
  - `tests/CMakeLists.txt` globs `tests/*/*.cmake`. `sfxt_xlive_core` is STATIC.
  - `XliveTypes.hxx` = the XLIVE_API §2 structs with `static_assert` sizes (XNADDR 36, XSESSION_INFO 60,
    XSESSION_SEARCHRESULT 92, XUSER_PROPERTY 24, XNQOSINFO 24, XOVERLAPPED 28, XUSER_SIGNIN_INFO 40), plus the
    error codes and flags used in §6-§8.
  - `ITransport.hxx` = ITransport + ITransportListener (the I2 operations one to one; callbacks may come on any
    thread).
  - `Context.hxx`: `struct Context { ITransport* transport; Identity id; Members members; SessionModule*
    sessions; SocketModule* sockets; ... }`, a thread-local `Current()` with a `Scope` RAII (so tests run N
    members in one process), and module create/destroy hooks declared, implemented by XC1/XC2.
  - `Api.hxx` declares every I/S ordinal from XLIVE_API §10 as a C++ function with the exact Win32 parameter
    list (namespace `xlive::api`, default calling convention). XC1/XC2 implement them; XD wraps them in
    `__stdcall`.
  - `FakeTransport`/`FakeHub`: N members in memory, manual clock, scripted loss and delay, I1 addressing.
  - `scripts/test.ps1 [-Label unit,ggpo,network,script] [-Full]`: configures `out` with `-DSFXT_BUILD_TESTS=ON`,
    builds, runs `ctest --test-dir out\sfxt -L <label> -j 4`, and runs `cargo test` for the bridge.
- **Interfaces.** I1, I2 (C++ codec), I6 (header only), I11 names.
- **Tests.**
  - `SfxtLinkProtocol`: every I2 frame round-trips; decoding a truncated or oversized frame fails cleanly; the
    golden json is produced and checked (byte hex per frame).
  - `SfxtXliveMembers`: seat/gen → IN_ADDR/XNADDR exactly per I1; IN_ADDR ↔ XNADDR lookups; a rejoin gives a new
    IN_ADDR.
- **Pass.**
  - Configures and builds on the current Ember pin with tests ON and OFF.
  - `scripts/build.ps1` output is unchanged (same files in `out\sfxt`).
  - `scripts/test.ps1 -Label unit` is green.
- **Game:** no.

#### EP: Ember submodule to V2 red (EMBER_PORT A4)
- **Files:** `.gitmodules`, `ember` (gitlink), `src/sfxt/ui/RoomScreen.cxx`, `src/sfxt/RoomOverlay.cxx`,
  `src/sfxt/lab/SfxtUiLab.cxx`.
- **What.**
  - Create the `sfxt-v2` branch in the Ember fork from `23760a0c7`, with "V2 kit: v2::SetPalette" and the
    `SFXT_SOURCE_DIR` CMake block placed before `include(cmake/sf4e_test_targets.cmake)`.
  - Push it (**needs the user's approval: a remote write**).
    Merge check: before `online/native` merges, `git -C ember fetch origin <gitlink sha>` must resolve the
    pin (`git ls-tree HEAD ember`); otherwise a clean clone's `git submodule update --init` fails with "not our ref".
  - Set `.gitmodules` to `branch = sfxt-v2` and pin it.
  - Apply the three SFxT compile fixes:
    - `ValueRow` → `LayOutBoardRow`/`MenuRowLayout`;
    - delete `v2::SetOn` and `selectSteps`, and step the Rules rows on **Left/Right only** (decision: no popup
      now);
    - `ApplyTheme(scale, 1.f)`.
  - No third palette commit (the HUD and cards stay orange; decision deferred to UI work).
- **Interfaces:** none new.
- **Tests:**
  - `scripts/build.ps1` green;
  - `SfxtUiLab --size 1280x720 --shot out\ui-shots` writes 8 PNGs, exit 0;
  - registered as `SfxtUiLabShots` (label `ui`) via `tests/ui/ui.cmake` *only if S0 has merged*, otherwise in
    UI1.
- **Pass:** builds; 8 shots; the lobby is red; Left/Right step Stage and Your delay in the lab (`--walk`).
- **Game:** no.

#### BR1: Bridge library split, local link server, hub mode
- **Files.**
  - Change: `rust/sfxt-bridge/Cargo.toml` (add `[lib]`), `rust/sfxt-bridge/src/main.rs` (dispatch `hub`, move the
    current host/join/list into `legacy.rs` byte-identical).
  - Create: `rust/sfxt-bridge/src/{lib.rs, legacy.rs, link.rs, seat.rs, route.rs, hub.rs}`,
    `rust/sfxt-bridge/tests/hub.rs`.
- **What.**
  - `link.rs`: the I2 codec plus a server (TCP listener and UDP socket on L).
  - `seat.rs`: the I1 seat table, generation counters, XNADDR builder and roomNonce.
  - `route.rs`: member table and session store (per (seat, xnkid)), datagram routing (unicast, 0xFF fan-out),
    virtual TCP connection table, LINE fan-out, duplicate-XUID and 7th-member deny.
  - `hub.rs`: `sfxt-bridge hub --link L`. Every connected xlive is a member. For each member i it binds
    `127.0.0.1:B_i+10+s` for every other seat s and relays GGPO directly (I4).
  - Print `LINK`, `SEAT`, `MEMBER` and `STATS`.
- **Interfaces:** I1, I2, I4, I5 (hub line), `!pair` untouched in legacy.
- **Tests** (`cargo test`, `tests/hub.rs` spawns the binary with fake xlive clients in Rust):
  - SEAT 0..3 by order and by `requestedSeat`; the 7th member gets DENY FULL; a duplicate XUID gets DENY 2.
  - MEMBER fan-out on join and leave; SESSION_PUT is broadcast and removed on host disconnect.
  - TCP OPEN → INCOMING → ACCEPTED → DATA both ways (1 MiB, order kept) → FIN gives recv 0; OPEN to a port no
    one answers → REFUSED within 1 s; member drop → RESET.
  - Datagrams at 60/s x 4 members x 10 s: 100 % delivered on loopback, byte-identical, source seat right.
  - GGPO: a UDP packet sent by "instance 1" to `B1+10+2` arrives at `B2+9` from `B2+10+1`.
  - Legacy `host`/`join` still build, and `--help` text is unchanged.
- **Pass:** `cargo test --release` green, `cargo clippy -D warnings`, `cargo fmt --check`.
- **Game:** no.

#### RX1: Guest-side trace with XLLN (experiment)
- **Files:** create `docs/design/online/GUEST_TRACE.md` (repo). Raw logs go in `D:\sfxt-re\tmp\rx1\`.
- **What.**
  - Copy (not junction) the game folder to `D:\sfxt-re\tmp\rx1\game\`, then put the Community 1.2 XLLN
    (`D:\sfxt-re\extract\community-patch-1.2\app\XLive.dll`) there as `xlive.dll` with XLLN debug logging on.
  - Run 2, then 3, then 4 instances on this PC (the multi-instance patch is built in).
  - Record:
    - the guest's full call order (SearchEx proc index, contexts and properties, QoS, the Create flags,
      JoinLocal/Remote timing);
    - the `XUserSetContext` values for every Endless and Scramble create/search option (settles the
      `u16[8]`/criteria layout);
    - the menu cursor paths and pad masks (`SFXT_PAD_LOG=1` with the current sidecar);
    - whether Scramble starts a 4-human 2v2, and what "Form Team" (kind 8) does;
    - the Endless queue rule;
    - whether a member that leaves mid-lobby can rejoin.
- **Interfaces:** none.
- **Tests:** n/a. The deliverable is the document with log excerpts and the exact call sequence as a replayable
  `tests/xlive/data/guest-sequence.txt` (format: one `Name args -> ret` per line, as I10).
- **Pass:** the document answers U1, U2, U3, U7 (Scramble/2v2), U8 and U9 with evidence lines.
- **Game:** yes (interactive, about 2 h).

#### RX2: Community address verification in fix11.i64 (experiment)
- **Files:** create `docs/design/online/ADDRESSES.md`.
- **What.** On a private copy `D:\sfxt-re\tmp\ida-online\rx2-fix11.i64`, check by reading Hex-Rays output:
  - every C address in I9, I10 and §3 of this plan;
  - the BATTLE_INPUT "delta guess" vftables (StateMachine, Memento, OfflinePost/Main, Stream, System 0xE39CEC);
  - XLIVE_API §12 (all rows) and the port of S:0xB49790;
  - the ONLINE_FLOW menu addresses (MenuEvent ctor ≈ C 0xA84450, App_InviteAccepted around 0xB36547);
  - the computer-rank global C 0x11C1614 with its writer C 0x7ED450 and the save offset that stores it (U4).

  Write a checker `D:\sfxt-re\tools\verify_online_addresses.py` (outside the repo) that prints OK/MISMATCH per
  row.
- **Tests:** the checker run is recorded in the document.
- **Pass:** every row is OK or corrected; corrections are listed at the top (they feed SC1/SC2's OnlineBuild
  table).
- **Game:** no (IDA headless).

#### RX3: Save location, instance isolation, benchmark prompt (experiment)
- **Files:** create `docs/design/online/SAVES.md`.
- **What.**
  - Find where `SXT_SaveData%016I64x` is rooted (follow `XLiveContentGetPath`/5355 into the compat stub, then
    run one instance and use Procmon).
  - Check whether two instances with the same save XUID corrupt each other.
  - Find the encoding of the computer rank (1..5 = A..E?) and a safe pre-seed: a sidecar write of 0x11C1614
    before the Online Battle item, or a seeded save copied into the per-instance save folder.
- **Pass:** a written recipe that the e2e harness (E2H) applies to give N instances isolated saves and no
  benchmark prompt, verified by hand once.
- **Game:** yes (one instance).

### Wave 2 (needs S0; run in parallel)

#### XC1: xlive core: user, notify, overlapped, handles, sessions, search, QoS
- **Files.** Create:
  - `src/xlive/core/{Identity.hxx, Identity.cxx, Overlapped.hxx, Overlapped.cxx, Notify.hxx, Notify.cxx,
    Handles.hxx, Handles.cxx, Session.hxx, Session.cxx, Search.cxx, Qos.cxx, ApiUser.cxx, ApiSession.cxx}`
  - `cmake/sfxt_10_xlive_session.cmake` (`target_sources(sfxt_xlive_core ...)`)
  - `tests/xlive/{session.cmake, identity_test.cxx, overlapped_test.cxx, notify_test.cxx, session_test.cxx,
    search_test.cxx, qos_test.cxx}`
- **What.** XLIVE_API §3-§7 for these ordinals: 5262, 5267, 5261, 5263, 5265, 5277, 5276, 5377(S), 5270, 651,
  5251(routed), 5256(routed), 1082, 1083, 5254, 5300, 5327, 5326, 5336, 5325, 5322, 5318, 5332, 5330, 5317(S),
  5319, 5320, 5323, 5333(S), 69, 70, 72, 71(S), 5315(S: returns 1), 5309(S), 5345(S), 5305(S), 5346(S), 5266(S),
  5310, 5311.
  - Sign-in is online from the first call.
  - (Superseded by COMPAT: no compat routes; a foreign handle is refused.) Handles are tagged `0xE3000000 | n`; anything else routes to compat (via a function pointer set by XD,
    null in tests).
  - Every Create/Modify/Join/Leave/Start/QoS-listen/Delete on a host session sends SESSION_PUT/DEL (I2).
  - Search answers from the cached 0x21 records: filter 0x800A/0x800B/0x10000001 equal, skip hidden
    (`flags & 0x300`), up to `min(2n, 25)`. Each result gets the host's contexts and properties plus 0x20008007
    (host XUID) and 0x40008109 (host name, UTF-16), laid out inside the caller's buffer. The two-call protocol
    returns 122 with a worst-case size.
  - QoS lookup is complete at return: flags 1|2|8 (or |4 if the listen is disabled), RTT = MEMBER rttMs,
    0xFFFF when the member is down.
  - D11 completion rules.
- **Interfaces:** Api.hxx (S0), I1, I2 SessionRecord, I10 xlive lines for these calls.
- **Tests.**
  - `SfxtXliveIdentity` (I1 XUID rules; offline XUID; name ≤15).
  - `SfxtXliveOverlapped` (InternalLow written last, verified by a watcher thread; 997 + done; `XGetOverlappedResult`
    996 never seen; Cancel on a done op; `ExtendedError` 0 on success).
  - `SfxtXliveNotify` (0x0A and 0x02000001 once; area filter; queue).
  - `SfxtXliveSession`:
    - host Create(0x2F, 5, 1) → JoinLocal → Modify → JoinRemote x3 (over-full private passes) → Start x6
      without End → LeaveRemote → End → Delete;
    - the record matches at every step on a 3-member FakeHub;
    - Migrate local and remote;
    - Delete with ov = NULL is synchronous.
  - `SfxtXliveSearch`:
    - the guest finds the host's session on FakeHub with a 92-B stride, contexts and properties plus
      0x20008007/0x40008109 inside the buffer;
    - a 0x300-closed session is hidden;
    - the first call returns 122 and a size of at least the second call's need;
    - SearchByID works.
  - `SfxtXliveQos` (pending is 0 at return; data round-trip; disabled sets flag 4; ServiceLookup fails and
    clears the pointer: FLOW).
- **Pass:** all green at `-L unit`; no test depends on wall-clock sleeps above 50 ms.
- **Game:** no.

#### XC2: xlive core: XNet addresses and XSockets
- **Files.** Create:
  - `src/xlive/core/{Net.hxx, Net.cxx, Sockets.hxx, Sockets.cxx, ApiNet.cxx, ApiSockets.cxx}`
  - `cmake/sfxt_11_xlive_sockets.cmake`
  - `tests/xlive/{sockets.cmake, address_test.cxx, sockets_test.cxx}`
- **What.**
  - XLIVE_API §7-§8 and TRANSPORT §7.5 for 51, 52, 73, 57, 60, 62 (allocation-free), 63, 65, 66, 75(S), 1, 2,
    3, 4, 6, 7, 8, 10-15, 18, 20, 22, 24, 27, 34.
  - The virtual socket table works per protocol namespace.
  - TCP:
    - the TCP side never sends partial data and never answers WOULDBLOCK (1 MiB cap, then RESET);
    - connect gives WOULDBLOCK, then the socket is writable after ACCEPTED, with data queued before that;
    - recv gives WOULDBLOCK until data comes; FIN → 0; RESET/REFUSED → -1 WSAECONNRESET/WSAECONNREFUSED;
    - the listener is readable while an INCOMING is pending; accepted sockets inherit FIONBIO.
  - Datagrams:
    - VDP/UDP sendto `(ina, port)` → I2 datagram to that seat, broadcast 255.255.255.255:1001 → seat 0xFF;
    - recvfrom gives `{AF_INET, htons(srcPort), IN_ADDR(srcSeat)}`.
  - A blocking `recvfrom` (port 1002) waits on an event; `XSocketClose` from another thread wakes it with
    WSAEINTR.
  - Select over the read/write/except sets; per-thread last error; the table is locked.
  - `XNetGetTitleXnAddr` returns 0x66 with the identity XNADDR from boot (BETA4, I1); before, 0 (PENDING) until SEAT, then 0x66 with the I1 XNADDR.
  - `XNetGetConnectStatus`: 2 while up, 1 for an unknown IN_ADDR of the room, 3 once the member left.
  - The ch3 kind-1 counter for I10.
- **Interfaces:** Api.hxx, I1, I2 TCP/datagram ops.
- **Tests.**
  - `SfxtXliveAddress`:
    - XNADDR.ina equals XnAddrToInAddr equals the recvfrom source equals getpeername on every one of 4 members;
    - InAddrToXnAddr returns the exact 36 B;
    - a rejoin gives a new IN_ADDR and the old one is LOST;
    - PENDING before SEAT.
  - `SfxtXliveSockets`:
    - the trace bring-up order (1002 blocking, 1000 VDP, 1000 TCP listen 16, 1001 broadcast);
    - guest connect → host accept → GetPeerName x2 → the 281-B JoinRequest arrives whole under 5 % fake loss
      and a fake split;
    - 1 MiB each way in order;
    - FIN → recv 0; member drop → WSAECONNRESET;
    - REFUSED → except set;
    - select readiness for every case;
    - the blocking 1002 recv is woken by close;
    - 10 000 VDP datagrams x 4 members with the source address right;
    - `XWSAFDIsSet`;
    - `XNetInAddrToString` dotted quad.
- **Pass:** green at `-L unit`, also under `-j 8` repeated 20 times (no flakes).
- **Game:** no.

#### XT: LinkTransport (the real ITransport)
- **Files.** Create:
  - `src/xlive/core/{LinkTransport.hxx, LinkTransport.cxx}`
  - `cmake/sfxt_12_xlive_link.cmake`
  - `tests/xlive/{link.cmake, link_transport_test.cxx, mock_bridge.hxx}`
- **What.**
  - An I2 client:
    - connects TCP `127.0.0.1:L` with a retry every 500 ms forever;
    - sends HELLO;
    - runs one reader thread, plus one UDP socket with REGISTER;
    - writes go through a single writer queue with no blocking on the game thread;
    - link down → `OnLinkDown`, then reconnect; a new SEAT then means a new identity (the core treats it as
      member left/joined).
  - Clock = `timeGetTime`.
- **Interfaces:** ITransport (S0), I2, I4 (L), I11.
- **Tests.**
  - `SfxtXliveLink` against `mock_bridge.hxx` (an in-test I2 server written from the spec): HELLO fields, SEAT
    delivery, TCP frame flow, datagram REGISTER/echo, reconnect after the server restarts, no game-thread call
    blocks for more than 1 ms while the server stalls.
  - `SfxtXliveLinkHub` (label `network`, skipped with exit 77 when `SFXT_BRIDGE_EXE` is unset): two
    LinkTransports through the real `sfxt-bridge hub` exchange TCP and datagrams. This is the C++ ↔ Rust check
    of I2.
- **Pass:** `SfxtXliveLink` green; `SfxtXliveLinkHub` green once BR1 has merged.
- **Game:** no.

#### IMP: Impairment model (C++ and Rust, one golden vector)
- **Files.** Create:
  - `tests/ggpo/impair.hxx` (header-only C++)
  - `rust/sfxt-bridge/src/impair.rs` (std only, self-contained, with `#[cfg(test)]`)
  - `tests/data/impair-golden.json`
  - `tests/ggpo/{impair.cmake, impair_golden_test.cxx}`
  - `scripts/tests/impair-rust-golden.ps1` (runs `rustc --edition 2021 --test src/impair.rs` standalone)
- **What.** I7 exactly: the parser, per-link decisions, the stream delay rule, and the golden file of 1000
  decisions x 3 configs (plain, jitter + loss, outage + drop_every).
- **Interfaces:** I7.
- **Tests.**
  - `SfxtImpairGolden` (C++, label `ggpo`): the decisions match the json bit for bit.
  - Rust: the same json, plus loss within ±0.5 % over 100k packets; zero config = pass-through; the parser
    rejects bad rules.
- **Pass:** both green on the same json.
- **Game:** no.

#### PL: Pure sidecar netplay logic
- **Files.** Create:
  - `src/sfxt/net/{SlotMap.hxx, PadPack.hxx, NetLines.hxx, DesyncSums.hxx, DelayChoice.hxx, WorstRift.hxx}`
    (header-only, no Windows or game includes)
  - `tests/sidecar/{logic.cmake, slot_map_test.cxx, pad_pack_test.cxx, net_lines_test.cxx,
    desync_sums_test.cxx, delay_choice_test.cxx, worst_rift_test.cxx}`
- **What.**
  - The I8 battle-plan builder: inputs are members, `bslots`/`bend` lines, the local mask, `D+0x4C` and the
    clock. Outputs: ready/invalid, machines in `player_num` order, the GGPO host seat, spectators.
  - Pad pack/unpack (D3).
  - Line format/parse.
  - N-way sums: final after 12; compared with each peer; the first mismatch is reported once per key; old keys
    ignored; a leaver does not block the others.
  - Delay = today's formula over the worst fighter median (2..4, `SFXT_DELAY` override).
  - Worst rift over N handles.
- **Interfaces:** I8, D3, D20.
- **Tests:**
  - `SfxtSlotMap`:
    - 1v1;
    - 3 members with a spectator;
    - 4 machines 2v2;
    - 3 machines with a local pair;
    - an overlapping mask → invalid;
    - a 3-bit mask → invalid;
    - a member missing by the 5 s timeout;
    - a stale `bslots` from before `bend` ignored.
  - `SfxtPadPack`, `SfxtNetLines`, `SfxtDesyncSums`, `SfxtDelayChoice`, `SfxtPacingWorstRift`.
- **Pass:** green at `-L unit`.
- **Game:** no.

#### E2H: E2e harness and verdict (no game in its own tests)
- **Files.** Create:
  - `scripts/e2e/{E2e.psm1, Invoke-E2e.ps1, GameWindow.psm1, Test-E2eVerdict.ps1, matrix.json}`
  - `scripts/e2e/flows/README.md` (flow syntax only; the real flows come with M1)
  - `tests/e2e/fixtures/*.log`
  - `tests/e2e/{verdict.cmake, verdict_test.ps1}`
- **What.**
  - TEST_PLAN §5.2-§5.8, adapted to D7 and I11:
    - the run folder `out\e2e\<stamp>-<scenario>\i<n>\{bin,data}`, a per-instance `sfxt.env`, B = 17000 + 100n;
    - an optional hub process (`sfxt-bridge hub --link 16900`);
    - start through the launcher; tile the windows;
    - the flow interpreter (`wait <log> <regex> <timeout>`, `press <mask>`, `emit`, `shot`), with the
      press.txt-deletion handshake;
    - preflight: the exe sha, `multi-instance: built in` (or `patched (13d7)`, and the same for `spectator round fix`, Beta 14), `XLiveInitializeEx`;
    - kill only the pids it started;
    - `provenance.json`/`artifacts.json`/`results.json`;
    - the RX3 save/rank recipe as a hook (`-SaveRecipe` script block, filled by M1).
  - The verdict is a pure function of the I10 logs with the TEST_PLAN §4.3 criteria.
- **Interfaces:** I10, I11, TEST_PLAN §4.3.
- **Tests:** `SfxtE2eVerdict` (label `script`), run over the fixtures:
  - a clean 2-player run;
  - a desync;
  - a missing `over`;
  - held frames in an expect-held cell;
  - an impaired run with 0 rollbacks (invalid);
  - mismatching finals;
  - a battle-plan-invalid line;
  - `ch3_inputs > 0` under ggpo.

  `Invoke-E2e.ps1 -DryRun` builds the run folder and envs for `two-hub` without starting anything.
- **Pass:** verdict tests green; the dry-run tree matches a checked-in expected listing.
- **Game:** no.

#### SC1: Sidecar instance, patches, native online item, bridge spawn
- **Files.**
  - Change: `src/sfxt/Sidecar.cxx` (OpenLog → `SFXT_DATA_DIR`; DllMain calls `instance::Apply()`; SpawnBridge
    gains the native form), `src/sfxt/Match.cxx` (press.txt path; the online item switch D15; the `flow:` line in
    FlowRowHook), `src/sfxt/Sfxt.hxx` (declarations).
  - Create: `src/sfxt/{Instance.hxx, Instance.cxx, OnlineBuild.hxx, OnlineBuild.cxx, EmberNetClient.hxx,
    EmberNetClient.cxx}`, `cmake/sfxt_20_sidecar_instance.cmake` (`target_sources(SfxtSidecar ...)`),
    `tests/sidecar/{instance.cmake, multi_instance_test.cxx}`.
- **What.**
  - `OnlineBuild` is a table keyed by `Build::name`, with these fields:

    | Field | Community | Steam |
    |---|---|---|
    | multiInstanceCmp | 0x56C654 | 0x56CB04 |
    | multiInstanceJump | 0x56C659 | 0x56CB09 |
    | saveXuidPush | 0x7F92F9 | 0x7FE4F9 |
    | inputDirectorVftable | 0xE39FBC | 0xE3EFEC |
    | inputRoundReset | 0x823040 | 0x828230 |
    | inputMessage | 0x823600 | 0x8287F0 |
    | inputStreamWrite | 0x822710 | 0x827900 |
    | computerRank | 0x11C1614 | 0x11C7814 |

    `System.cxx`'s positional `Build` table is not touched.
  - `MultiInstanceState(bytes)` and the patch (D5).
  - The save XUID patch (`6A 01` → `6A 02` unless `SFXT_SAVE_XUID=online`).
  - `EmberNetClient` resolves I6 (null-safe).
  - Online item: with EmberNet and a seat, jump to the original case target (read from the table before it is
    overwritten); otherwise open the room overlay (as today).
  - `SFXT_ROOM` at boot spawns `sfxt-bridge host|join … --base B` (+ `SFXT_BRIDGE_ARGS`, `--impair`), or nothing
    for `hub`. The UI's Host/Join use the same native form when EmberNet is present.
  - The `online: seat` line when EmberNet_Self first reports one.
  - The I10 sidecar DllMain, flow and online lines.
  - The rank pre-seed per RX3 if RX3 is done; otherwise behind `SFXT_BENCH_RANK=<n>` (writes 0x11C1614 once at
    the main menu).
- **Interfaces:** I6 (consumer), I10, I11, D5, D15, D17.
- **Tests:**
  - `SfxtMultiInstancePatch` (fc1d bytes → built in; 13d7 → patch; garbage → unknown).
  - A manual game smoke test, recorded in the PR: one instance with the game folder's xlive (`SFXT_XLIVE=game`)
    still plays offline, and the log has the new lines.
- **Pass:** unit green; `build.ps1` green; the smoke log has `multi-instance: built in`, `save xuid: offline
  (patched)`, `flow:` lines and `online: room overlay item` (no Ember xlive yet).
- **Game:** yes (a 5-minute smoke test).

### Wave 3

#### XD: xlive.dll, launcher import redirect, packaging (deps: XC1, XC2, XT)
- **Files.**
  - Create: `src/xlive/dll/{xlive.def, Ordinals.inc, Exports.cxx, EmberNet.cxx, DllMain.cxx}`,
    `cmake/sfxt_30_xlive_dll.cmake` (SHARED target `xlive`, output `xlive.dll`, links `sfxt_xlive_core`
    ws2_32 winmm), `tests/xlive/{dll.cmake, exports_test.cxx}`.
  - Change: `src/sfxt/Launcher.cxx`, `scripts/package.ps1`, `installer/sfxt-ember.iss` (file list if it does not
    glob).
- **What.**
  - `Ordinals.inc` is one X-macro row per ordinal: `(ord, Name, argBytes, F|I|S)`. It generates:
    - `.def` rows: F → `"sfxt_xlive_compat.#N"` forwarders; I/S → Ember thunks; 114 in all; (superseded by COMPAT: no F rows, every row is an Ember thunk)
    - `__stdcall` thunks over `xlive::api`;
    - a `static_assert` that the thunk's parameter bytes equal `argBytes` for every I/S row.
  - 5297 opens `<SFXT_DATA_DIR>\xlive.log`, builds the Context from I11, starts LinkTransport, returns S_OK.
  - EmberNet exports per I6.
  - (Superseded by COMPAT: nothing is routed.) XCloseHandle/XEnumerate route F handles to compat via `GetProcAddress(LoadLibrary("sfxt_xlive_compat.dll"),
    MAKEINTRESOURCE(n))`.
  - Launcher:
    - unless `SFXT_XLIVE=game`, create the game process suspended (`DetourCreateProcessWithDllsW` with
      `CREATE_SUSPENDED`);
    - rewrite the `xlive.dll` import descriptor name to the full path of `xlive.dll` beside the launcher (the
      method proven in SFXT_ONLINE "Loading Ember's xlive.dll");
    - resume;
    - the launcher log moves to `SFXT_DATA_DIR`.
  - package.ps1 adds `xlive.dll` (and its .pdb to the symbols zip).
- **Interfaces:** Api.hxx, I6, I10 (xlive lines), I11, D22, D23, D24.
- **Tests:**
  - `SfxtXliveExports`:
    - `LoadLibrary(out\sfxt\xlive.dll)` exports exactly the 114 ordinals;
    - the F rows are forwarders to `sfxt_xlive_compat.#N` (read the export directory); (superseded by COMPAT: no F rows, every row is an Ember thunk)
    - the I/S rows are not;
    - calling 62 and 34 through a raw `__stdcall` pointer leaves ESP unchanged (inline asm check) for the 6
      replaced exports.
  - Compile-time asserts for all rows.
- **Pass:**
  - Unit tests green.
  - A manual game check, recorded: the launcher starts the game with Ember xlive (the `xlive.log` has
    `XLiveInitializeEx`, `XUserGetSigninState -> 2`), the main menu and offline Versus work, the save loads
    (the profile is the same as before), and `online: native item` appears.
- **Game:** yes (a 10-minute check).

#### BR2: Bridge QUIC mesh over the Iroh star (deps: BR1, IMP)
- **Files.**
  - Change: `rust/sfxt-bridge/src/{main.rs, lib.rs, route.rs}`, `Cargo.toml`.
  - Create: `rust/sfxt-bridge/src/{net.rs, quic_link.rs, local.rs}`,
    `rust/sfxt-bridge/tests/{mesh.rs, ggpo_mesh.rs, impair_e2e.rs}`, `scripts/tests/bridge-star-public.ps1`.
- **What.**
  - `host --base B` / `join <t> --base B`: the I2 server for its own xlive on L; the I3 control stream; seats
    assigned by the host (I1).
  - Datagrams use the I3 header with a uni-stream fallback above `max_datagram_size()` (logged once with the
    size).
  - Virtual TCP: one QUIC bi-stream per connection per hop; the host relays guest↔guest by opening the onward
    stream and copying both ways after the accept byte.
  - GGPO: bind `B+10+s` per remote seat and send to `B+9`.
  - Member down → RESET its streams, MEMBER down, drop its sessions. Host gone → every guest says `MEMBER 0
    down` and exits after 2 s.
  - RTT = QUIC `rtt()` (summed over both hops for a relayed pair), reported in MEMBER.
  - `--local`: no relays or discovery; the ticket is `node-id@127.0.0.1:port`.
  - `--impair`/`!impair` per I7 at the origin bridge.
  - `STATS sent <n> dropped <n> delayed_ms_mean <x>` (I5) on stdout at exit, in every mode (hub, host, join): the
    e2e verdict reads it as the proof that the shim ran (`scripts/e2e/README.md`).
  - Short codes and the public list (`!public`) carry over with `players/6`.
- **Interfaces:** I1-I5, I7.
- **Tests** (`cargo test`, all `--local`, spawning 1 host + 3 guests):
  - `mesh.rs`: seats 0..3; FULL at the 7th; every ordered pair exchanges TCP (1 MiB, order kept) and VDP (60/s x
    10 s, ≥99.9 %, p99 added latency ≤5 ms); a guest leaves and rejoins with a new gen; host exit ends the
    guests in 15 s.
  - `ggpo_mesh.rs`: 4 members, GGPO ports per I4 deliver both ways with the right source port.
  - `impair_e2e.rs`: `delay=50,jitter=10,loss=3,seed=7` is measured within ±5 ms mean and ±1 % loss, and the
    `STATS` line is present.
  - The public route is manual (`bridge-star-public.ps1`, label `network`).
- **Pass:** cargo green; the legacy forced room still works (an `!pair` test from BR1 kept).
- **Game:** no.
- **As built** (where the package fills a gap or goes past the list above; no frozen interface changed):
  - Files: `net.rs` is split into `net.rs` (CLI, shaping, stdin, exit), `net/host.rs` and `net/guest.rs` (size).
    `local.rs` also holds what the hub shares (link writer, ordered stream release, `Stats`, `emit`); `hub.rs`
    uses it. `rooms.rs` gets `post_room` (capacity 6). The tests share `tests/common/mod.rs` (`hub.rs` moved onto
    it). `tests/bridge/bridge.cmake` registers the script as `SfxtBridgeStarPublic` (label `network`), which runs
    the ignored `mesh.rs::public_star` over Iroh (public route, then relays only) and BR1's legacy `!pair` test.
  - L for `host`/`join` is `SFXT_LINK_PORT` (I11), else B: I5 has no `--link` for them.
  - The host is a `Router` (as the hub) whose links are its own xlive and one control stream per guest xlive; a
    guest's virtual TCP streams and datagrams are that link's, so guest⇄guest relay is the router's. Seat 0 is
    kept for the host's xlive and a guest's `requestedSeat` is ignored (I1), so a sixth guest is FULL even while
    the host's xlive is not connected.
  - The host tells a control stream from a TCP stream by its first two bytes (`'T' 0x02` never starts a HELLO).
    A guest's xlive that reconnects opens a new control stream on the same connection: a new seat generation.
  - A second xlive on one bridge is told DENY FULL. A guest that gets DENY passes it on, prints `FULL` for a
    full room, and exits (with `STATS`).
  - RTT in MEMBER: the host measures each guest's hop once a second; a receiver is told the sum of both hops
    (0 for itself), again when it moves by 2 ms or more. QUIC keep-alive 1 s, idle timeout 8 s: a killed host is
    noticed in about 8 s, and its guests exit 2 s later.
  - Impairment at the origin: datagrams per destination seat (a guest fans out `0xFF` itself); stream answer,
    data and FIN in order per destination. Opening a stream is not delayed. GGPO datagrams carry ports 0.
  - `--local`: no short code and no public list (both need the internet). `SFXT_BRIDGE_RELAY_ONLY=1` (a test
    switch, not in I11) drops direct paths so every packet goes by a relay.

#### GG1: GGPO mesh impairment test, 2-4 machines plus spectators (deps: IMP)
- **Files.** Create:
  - `tests/ggpo/{ggpo_mesh_impairment_test.cxx, mesh.cmake}`
  - `scripts/tests/ggpo-matrix.ps1`
  - `tests/ggpo/delay_rollback.cmake` (registers Ember's `ggpo_delay_rollback_test.cxx` as
    `SfxtGgpoDelayRollback*` and Ember's GGPO regression tests as `SfxtGgpo*`)
- **What.**
  - TEST_PLAN §3.3 with D3: `--players N` machines, input 4 B = 2 x u16, the plan's pad packing (PL's
    `PadPack.hxx`, included header-only).
  - One proxy socket per ordered pair, impairment per I7, spectators added by player 1 before sync, the oracle
    digest, and `--corrupt-restore`.
- **Interfaces:** I7, D3, PL `PadPack.hxx` (wave 2, header only).
- **Tests** (label `ggpo`, each ≤ 90 s):
  - Ember's 4 rows;
  - Mesh2 (50,10,1), Mesh3 (40,10,1), Mesh4 (50,10,2), Mesh4Asym (0-3:120,20,2 both ways);
  - Mesh2Spect1, Mesh2Spect2, Mesh4Spect2 (fails today if 16-B spectator input breaks: this is the D3 proof);
  - Mesh4Outage (1-2: outage 5000+1500, held allowed, no disconnect);
  - Mesh4CorruptRestore;
  - `-Full` runs the 60-cell matrix x N ∈ {2,3,4} into `matrix-results.json`.
- **Pass:** the CI cells are green; depth ≤ min(8, L+J−d+2+lossBump); rollbacks > 0 in impaired cells;
  spectator digests equal the oracle.
- **Game:** no.
- **As built (deviations, 2026-11-08).** The TEST_PLAN §4.2 CI cells are registered too (`SfxtGgpoMesh2Clean`,
  `…Lag100/150/250Delay8/250Delay4`, `Mesh3Lag150`, `Mesh4Lag150`); the default delay is 2 (D20's floor), `--delay auto`
  is PL's DelayChoice and is what `-Full` (`SfxtGgpoMatrix`, skipped without `SFXT_TEST_FULL=1`) uses. Default slots use
  both pad halves (2 machines: 0x3/0xC; 3: 0x3/0x4/0x8). §4.3 read for N machines: (1) depth per incoming link uses
  the *sender's* delay (`ceil(oneway)+ceil(jitter)−d_q`); (2) for N > 2, GGPO confirms a frame only after every peer
  reported it (PollNPlayers), so the held rule uses the slowest two-hop path q→i→p plus lossBump, not the one-way
  link. Measured: 4 machines at (50,10,2) with delay 2 hold ~2-3 % of frames, which is expected under (2), so Mesh4
  allows held frames (Auto picks 4 there and holds none); (3) where a path outlasts the 8-frame window or has an outage,
  the unpaced test's held frames open a rift that adds to every rollback, so the depth bound there is 8; (4) §4.3's completion bound is checked in-process against the nominal
  unimpaired time (frames x 1/60 s): 1.5x, or 2.5x when held frames are expected, except that where the slowest
  confirmation path P outlasts GGPO's 8-frame window a peer advances at most 8 frames per P, so the bound is
  max(2.5, 1.5 x P/8). Calibrated on this PC (3 runs per row, 2026-11-08): the unheld rows run at 1.0-1.03x (one
  Mesh2Lag100 run took 1.91x; 8 reruns took 1.0x), the held rows reach 2.29x (Mesh4Asym), and Mesh3Lag150 and
  Mesh4Lag150 (P = 21) take 2.65-3.16x, over 2.5x, against a bound of 3.94x.

#### SC3: Online battle detection, native bot, battle log lines (deps: SC1)
- **Files.**
  - Change: `src/sfxt/Sidecar.cxx` (Update: online director detection; ReadPadsHook: native bot into local
    slots; `e2e:` lines), `src/sfxt/Sfxt.hxx`.
  - Create: `src/sfxt/{OnlineBattle.hxx, OnlineBattle.cxx}`, `cmake/sfxt_21_sidecar_online.cmake`.
- **What.**
  - On a new System, find the Input::Director by vftable (OnlineBuild), with `D = [dir+0x54]`.
  - Log `e2e: director slots …` and the battle start/over/summary lines (I10).
  - On native netcode (`SFXT_ONLINE_ROLLBACK=0`) with `SFXT_BOT`, the bot pad goes into every local-human slot
    (`D+0x4C & D+0x50`) in ReadPadsHook, only between Fight and Finish (from D+0x128). (Removed by ROLLBACK-ONLY:
    the bot plays an online battle through GGPO.)
  - `net: native round <D+0x24> frame <D+0x58> checksum <GameplayChecksum>` every 10th frame. (Removed by
    ROLLBACK-ONLY, with `NativeChecksum`, the tracker's checksum points and the native summary line.)
  - Log D+0x88 and D+0x20110 transitions once per round (settles BATTLE_INPUT Q2).
  - No director writes yet.
- **Interfaces:** I9 (read-only parts), I10.
- **Tests:** unit: none new (logic is in PL). A game check comes with M1.
- **Pass:** `build.ps1` green; the offline lab regression (`SFXT_LAB=8` forced Versus with `SFXT_BOT`) logs no
  new mismatches over 3 matches.
- **Game:** yes (the offline lab regression, about 15 minutes).
- **As built (2026-11-08).**
  - Files: the plain part (the I10 lines, the per-update tracker) is `OnlineBattleLog.{hxx,cxx}`, unit-tested by
    `SfxtOnlineBattleLog` (`tests/sidecar/online_battle.cmake`); `OnlineBattle.{hxx,cxx}` reads the game.
  - The Fight..Finish flag is **D+0x20128** (the line above said D+0x128): Hex-Rays on C 0x823600 sets it to 1 with
    mode 2 and clears it on RoundStart; it is set offline too.
  - The battle ends when team 0's matches-played counter (+0x44) rises, or when its System has had no Update for
    2 s. A Versus rematch reuses the System: a director key change or a frame going back reopens it as a new battle.
  - `net: native` checksums leave out the Input::Director's rings: each machine's rings hold its own confirmed
    slots and predictions for the others, so they differ between peers whose battles agree. The exclusion matches D's
    object (the Detail::Director memento, the MementoTable key), not the Input::Director facade, which has no memento.
  - The native checksum runs only with `SFXT_BOT` set (harness runs): it calls the game's memento code on the
    retail native-netcode path. Without it the summary has `finals 0`. In mode 2 a sum is taken only on a frame below
    D+0x60 (confirmed), so high-ping cells, where D+0x58 runs ahead of D+0x60, may log few native sums.
  - On native netcode the start line knows only this machine's role (D+0x14); every other up member is listed as a
    machine until SC2's `bslots`. The summary has `refused 0`, `desync -1` and `ch3_inputs -1` (xlive counts them);
    a native rollback is an update where D+0x20110 rose or D+0x58 went back. Every online battle is `netcode
    native` until SC2.
  - Every battle (offline too) logs `e2e: director slots`, `input: round <k> <mode|rollback request|fight> a -> b
    at frame f` once per round, `input: round <k> over: ...` and `input: battle over (<why>) ...`. Slot types come
    from the masks (2 = computer, types 2 and 3 share D+0x50).
- **Fix (2026-11-09, branch pkg/SUMS): native sums leave out the fighters' Command::Component.** (Superseded by
  ROLLBACK-ONLY: the native sums are gone. `FighterComponentRange` stays for the lab, `SFXT_LAB_KO`; the finding below
  is kept as the record of why a mode-1 battle keeps uncorrected predictions.)
  - Seen: M1 2-PC run 2 (`D:\sfxt-re\tmp\e2e-runs\20261109-0256-m1-2pc-run2\analysis`): every `net: native` sum
    agreed through the intro and each battle's first pre-Fight frames, then differed from the first sum after the
    first KO on (frame 2290 for a KO at 2282; 2760 for 2753) into every later round, with every KO frame, round
    and winner the same. No sum is taken in Fight: the frame being stepped is always at or past D+0x60, so "8
    frames after the KO" is only the first frame compared after the divergence, not where it starts.
  - Cause (Community fc1d9604, Hex-Rays): the ring write C 0x822890 requests a replay only when D+0x88 == 2, and
    Finish (message handler C 0x823600) sets D+0x88 = 1. The frames between the confirmed frame and Finish ran on
    the other machines' predicted input, and the inputs that arrive after Finish are written to the rings without a
    replay. Each machine keeps its own predictions in the fighters' state from then on.
  - Which state (lab, `SFXT_LAB_KO=<n>,<m>`: m frames after each KO, replay from n frames before it with one slot's
    input predicted, against the faithful replay): test PC runs `ko2` and `ko4`
    (`D:\sfxt-re\tmp\e2e-runs\20261109-sums-lab\testpc\`, 5 KOs, RYU/KEN vs KAZ/JIN): a predicted slot changed only
    that team's two fighters, 7-12 bytes each, all inside the fighter's Command::Component memento (bytes
    +0x21bc..+0x25ac there: input command buffers). The same runs also replayed with the global seeds moved after the
    KO and with the sim at 24-bit x87; both changed nothing, so the seeds and the precision are not the cause, and
    those two variants were then removed from the probe. The component is not reset at RoundStart, which is why the M1
    sums still differed from frame 10 of the next rounds.
  - Fix: `NativeChecksum` zeroes each fighter's Command::Component bytes (`FighterComponentRange`: the fighter
    memento's start table at dwords 1790..1795, written by the construct C 0x8CEE70 / S 0x8D4060 in the order
    Action, Command, UniqueControl, Status, GemControl, ColorFade, by the getters' component type keys). With that
    filter the lab's predicted replays differ from the truth in no hashed byte (`0 outside the fighters'
    Command::Component` on all 5 KOs). The GGPO sums (`sum` lines) are unchanged.
  - Cost: the native sum no longer checks any state in Command::Component (about 1 KB per fighter, including any
    charge or motion counters there), so a divergence that stays inside that component shows only once it reaches
    other hashed fighter state. The GGPO `sum` lines still hash it. The mask is the whole component, not only the
    bytes the lab saw change (+0x22f2..+0x254c): those came from 5 KOs of bot input and other inputs can change other
    bytes.
  - `SFXT_STATE_DUMP=1` also writes the state behind each native sum, `native-<battle>-<round>-<frame>.txt` in the
    data folder (one `class hexbytes` line per object, as hashed), so an M1 run can diff two machines object by
    object if the sums still differ.
  - Not covered: the two-machine confirmation (M1 runs after integration; DEV may not run the game in a package).
    The lab's own replay across a KO is not faithful (`truth vs live`: fighters, Team, Time and Match directors
    differ when the replay starts before the KO); that is the known KO resim gap, not a native-sum matter.

#### UI1: Native room screens in V2 red (deps: EP, SC1)
- **Files.**
  - Change: `src/sfxt/ui/RoomScreen.{hxx,cxx}`, `src/sfxt/lab/SfxtUiLab.cxx`, `src/sfxt/RoomOverlay.cxx`.
  - Create: `src/sfxt/NativeRoom.{hxx,cxx}`, `cmake/sfxt_22_native_room.cmake`, `tests/ui/ui.cmake`.
- **What.**
  - An "Online home" view when EmberNet is present: Host room, Join by code, Public rooms; then a member list of
    up to 6 (name, seat, ping band via `DrawMemberRow` + `LatencyMark`, host mark); the room code; the hint "Now
    open LIVE Battle → Online Battle → Endless".
  - Actions call SC1's native spawn.
  - Room.cxx (the forced room) is untouched and is still used when EmberNet is absent.
  - Lab states for 2, 3 and 4 members.
- **Interfaces:** I6, I5 (spawn args via SC1).
- **Tests:** `SfxtUiLabShots` (label `ui`): `--shot` writes the expected file count, including the new states;
  `--walk` reaches every action.
- **Pass:** shots green; manual review of the red screens.
- **Game:** no.

### Wave 4

#### M1: Milestone 1: two instances, room -> lobby -> rollback battle (deps: XD, BR1, SC3, SC2, E2H; uses RX1, RX3)
- **Since ROLLBACK-ONLY (2026-11-09):** M1 means room -> Endless lobby -> a GGPO rollback battle on the game's online
  battle (the director override, SC2), on one PC over the hub (`two-hub`) or on two PCs (`two-pc`, which also replaces
  `m3-2pc`). There is no native-netcode M1 any more; the native checksum comparison below is gone, the GGPO finals
  (`battle <n> finals agree`) and the live desync check judge it.
- **Files.**
  - Create: `scripts/e2e/flows/{host-two.flow, guest-two.flow, host-rematch.flow, guest-rematch.flow}`,
    `tests/xlive/data/host-sequence.txt`, `tests/xlive/trace.cmake`, `tests/xlive/trace_replay_test.cxx`.
  - Fixes go only in XC1/XC2/XD/SC1/SC3 files, as needed.
- **What.**
  - Scenario `two-hub` (TEST_PLAN `two-loopback`, D7):
    - host: Create Endless;
    - guest: Search, and the game joins;
    - 1 match with bots;
    - back to `EB_Lobby`;
    - a rematch (Start x2 on one handle).
  - Cursor paths from RX1, else record them with `SFXT_PAD_LOG` plus shots.
  - `SfxtXliveTraceReplay` replays the TRACE host order and RX1's guest order on FakeHub.
- **Tests:** `Invoke-E2e.ps1 -Scenario two-hub` 3 runs in a row, plus `SfxtXliveTraceReplay`.
- **Pass:**
  - Both logs reach `e2e: battle 1 over` with the same winner and rounds.
  - `XSessionStart` ≥ 2 on the host.
  - No crash.
  - (Was: the `net: native` checksums agree. Now: no `DESYNC:`, the GGPO finals agree, every battle `netcode ggpo`,
    none cancelled.)
  - The verdict is green 3/3.
- **Game:** yes.

#### SC2: GGPO on the online battle, 2-4 machines plus spectators (deps: SC3, PL)
- **Files.**
  - Change: `src/sfxt/Sidecar.cxx` (OpenSession → N-machine form; NetplayFrame/Pace/LivePad/GgpoEvent/sums via
    EmberNet lines; `g_ggpoPads` from the plan), `src/sfxt/OnlineBattle.{hxx,cxx}` (I9 hooks),
    `src/sfxt/Sfxt.hxx`.
  - Create: `src/sfxt/NetSession.{hxx,cxx}`, `cmake/sfxt_23_sidecar_ggpo.cmake`.
- **What.**
  - The I9 hooks, attached in DllMain when OnlineBuild has them.
  - On an online battle with rollback on:
    - send `bslots`;
    - build the plan (PL);
    - open GGPO: `ggpo_start_session(N, 4, B+9)`, one LOCAL player, a REMOTE at `127.0.0.1:B+10+seat` per other
      machine, spectators on the host, `start_spectating` on a spectator;
    - delay = PL DelayChoice;
    - disconnect timeout 10 s.
  - `LivePad`/bot fill this machine's ≤2 slots (packed).
  - The pacer runs on the worst rift over the remote handles.
  - Sums go to every member (I8 key).
  - `bend` at the end.
  - Peer loss: any fighter lost → end the battle as today (`g_peerLost`). The 2v2 drop policy is U12.
  - The bridge's stdout (SC1's spawn pipe) is also appended, line by line, to `instance::DataPath(L"bridge.log")`
    when `SFXT_BRIDGE_LOG` is not 0 (I11; the e2e harness sets it),
    where the e2e verdict reads the I5 `STATS` line in bridge scenarios. Harness-only; I5's format is unchanged.
  - The legacy forced-room path is unchanged when EmberNet is absent.
- **Interfaces:** I4, I6, I8, I9, I10, D3, D4, D20.
- **Tests:**
  - PL units (already present);
  - `build.ps1`;
  - the offline lab regression as in SC3;
  - a high-bit case: a local pad with a bit above 16 set gives the same checksums on every machine (each slot,
    local ones included, is fed from `UnpackSlotPads` of `ggpo_synchronize_input`, PadPack.hxx);
  - `SFXT_GGPO=8` SyncTest still runs on a forced Versus.
- **Pass:** builds; no offline regression. Online validation is M3.
- **Game:** yes (the regression only).
- **As built (2026-11-08; the review fixes added I11's `SFXT_BRIDGE_LOG`, no other frozen interface changed).**
  - Files: the pure parts are header-only in `src/sfxt/net/`: `SessionLayout.hxx` (the session a plan gives a machine:
    player_num order, LOCAL/REMOTE, I4 ports, the host's spectators, a spectator's host endpoint, or why there is none),
    `DirectorOverride.hxx` (I9 on D's bytes) and `BattleNet.hxx` (one machine's I8 lines: bslots/bend out, lines into
    SlotMap and DesyncSums, members that leave or rejoin with a new generation forgotten, the bridge's MEMBER rtt
    sampled 1/s per member for DelayChoice). Units `SfxtSessionLayout`, `SfxtDirectorOverride`, `SfxtBattleNet`
    (`tests/sidecar/net_session.cmake`). `NetSession.{hxx,cxx}` drives GGPO from a layout and has no game code, so
    `SfxtNetSession*` (`tests/ggpo/net_session.cmake`, label ggpo) runs the sidecar's own chain in one process: bslots
    over a line bus, the plan, the layout, NetSession, behind a stand-in for the bridges on I4's ports with GG1's I7
    model (2, 3, 4 machines, spectators, asymmetric links, the high-bit case, a fighter, a spectator and the GGPO host
    lost). The I9 hooks are `online::AttachDirectorHooks` in `OnlineBattle.cxx`; `GgpoSummaryLine` is in
    `OnlineBattleLog`.
  - I9: the spectator role is kept across a battle's rounds (a later reset reads D+0x14 as the override left it, 0); a
    new D or key 7 (Init) starts the record over. A key of 8 or more writes no ready word (it would land in the rings).
    `SFXT_ONLINE_ROLLBACK` was read as a number (`!= 0`; removed by ROLLBACK-ONLY). Under the override the `e2e: director` line reports the roles
    as the game set them up (the record), not the rewritten masks.
  - The `e2e: battle <n> start` line of a GGPO battle waits for its plan (`netcode ggpo`, machines and spectators from
    the plan, the delay set); a battle that never opens a session logs it at its end with the room's roles and delay 0.
    Its summary takes GGPO's rollbacks, deepest, replayed, held and refused frames, the finals exchanged and the first
    desync frame; `ch3_inputs` stays -1 (xlive counts them, D21). No `net: native` sums on a GGPO battle.
  - GGPO's spectator backend has no disconnect timeout (`ggpo_set_disconnect_timeout` is unsupported there):
    `NetSession::HostSilence` takes the host as lost after twice the timeout with no frame. GGPO saves no state on a
    spectator, so the sidecar takes its sums after each played frame, under the frame count the players save the same
    state with. A spectator 30 or more frames behind plays two frames an update until it has caught up.
  - The session lives from the plan to the battle's System gone (through the outro after the match is counted), then
    `bend`; a rematch on the same System is a new battle (new n). A plan still pending at FIGHT holds frames (at most
    SlotMap's 5 s). No seat, an invalid plan, no layout or a session that fails to open: logged, and the battle runs on
    this machine alone (`battle plan invalid` fails the verdict). It is not quiet when the members cannot all be on GGPO:
    an invalid plan with a member missing (one without the switch or SC2 sent no bslots) or a ready plan whose session
    does not open (or has no layout) sets `g_peerLost`, so the HUD shows the `Match over` notice. A notice, not a
    refusal: the battle still runs on this machine's overridden D (no session to drop), and the native peer is not
    changed. No seat, an invalid plan with every member's bslots, and a spectator missing from a ready plan stay quiet.
    A fighter lost (or a spectator's host), in the intro too: `g_peerLost` as today, the session is dropped and the
    rest of the battle is local; a spectator lost is only logged. (Superseded by ROLLBACK-ONLY: no seat, an invalid
    plan, no layout or a session that does not open cancels the battle for every member, `bcancel`; it is never run on
    this machine alone. A fighter lost is unchanged.)
  - The MatchStart seed hook also seeds when the newest director reset ran under the override (the session opens only
    after MatchStart). Members are re-read every 250 ms; lines every update and every Present. The netplay assumes
    Present and the battle update share the main thread, as the legacy pair does; a lock covers it otherwise, and the
    threads are logged once (`net: present on thread`).
  - A peer whose System ends first closes its session; the others are at most a few frames behind in an outro whose
    inputs are ignored, inside GGPO's 8-frame prediction, so they do not hold. M3 checks this across rematches.
  - Game check (2026-11-08, Community fc1d9604, one instance, `SFXT_ONLINE_ROLLBACK=1`, Ember xlive, forced all-human
    Versus with `SFXT_BOT`; no online battle is reachable before M1): the I9 hooks attach and stay inactive offline (no
    override line, `online 0`); Present and the battle update share one thread (logged). `SFXT_LAB=8` over two full
    matches and a rematch restart: 5 of 1367 resim checks differ, all fighter pose bytes, the same class and rate as
    SC3's run (6 of 1700). `SFXT_GGPO=8` still starts and steps; it hits `CHECKSUM MISMATCH` on the first Fight frame
    (542), exactly as the online/native sidecar built from the same tree does in the same run (a known round-start
    transient, not SC2). Logs in `D:\sfxt-re\tmp\sc2\`.
### Wave 5

#### M2: Over the bridge, 2-4 members (deps: M1, BR2)
- **Since ROLLBACK-ONLY:** every battle is a rollback battle. `two-bridge` and `host-quit` stay; the native
  `three-spectate`, `four-endless` and native `drop-mid-battle` are gone (their GGPO forms are M3's
  `three-rollback-spect`, `four-rollback` and `drop-mid-battle`).
- **Files:** create `scripts/e2e/flows/{host,guest}-{three,four}.flow`, `…-drop.flow`, `…-hostquit.flow`.
  Fixes in BR2/XC*/SC* files.
- **What.** The scenarios `two-bridge`, `three-spectate`, `four-endless`, `drop-mid-battle` (native), and
  `host-quit` (TEST_PLAN §5.1), through `--local` bridges.
  - Log D+0x28 and the player types per instance (U6).
  - Check that 4 instances hold their frame rate (U15).
  - Check Scramble with 4 humans if RX1 says it exists (U7).
- **Pass:**
  - Every scenario's verdict is green 2/2.
  - The bridge `STATS` show no drops unimpaired.
  - `three-spectate`: the spectator logs `e2e: director … spectator 1`.
  - `drop`: the remaining members return to the lobby (`XSessionModify` after the drop).
- **Game:** yes.

#### M3: Rollback, 2-4 machines plus spectators, impaired (deps: SC2, M2, GG1)
- **Files:** create `scripts/e2e/flows/*-rollback.flow`. Fixes in SC2/XC*/BR2 files.
- **What.**
  - `two-rollback` over the L2 matrix rows of TEST_PLAN §4.2 (bridge `SFXT_IMPAIR`), then
    `three-rollback-spect`, `four-rollback` (2v2 if U7, else 2 fighters + 2 spectators), `drop-mid-battle`
    (was `drop-mid-battle-ggpo`), and `synctest-online` (`SFXT_GGPO=8` on the online battle).
  - (Was: then flip the default `SFXT_ONLINE_ROLLBACK=1`. ROLLBACK-ONLY removed the switch: rollback is always on.)
- **Pass:**
  - TEST_PLAN §4.3 for every cell.
  - `ch3_inputs = 0` during every ggpo battle (D21).
  - No `battle plan invalid`.
  - Spectator finals equal the players'.
  - 5 rematches in the 0 ms row with no desync across round/frame restarts.
- **Game:** yes.

### Added packages (2026-11-08, from the owner)

#### DECK: Steam Deck/Linux install, icon and art (wave 1, no game)
- **Files.** Create `assets/brand/` (SFxT Ember icon set in the V2 red look: `sfxt-ember.ico` 16-256,
  Steam square icon 256, grid wide 920x430, portrait 600x900, hero 1920x620, logo PNG), its generator
  `scripts/brand/build-sfxt-brand.py` (from Ember's `scripts/build-ember-brand.py`), `scripts/linux/
  install-linux.sh`, `scripts/linux/steam-shortcut.py` (from SF4 Ember's `src-linux` worktree:
  `scripts/install-linux.sh`, `scripts/steam-shortcut.py`), `docs/guides/LINUX.md`.
- **What.** Find Steam (native/Flatpak/Snap), the SFxT library and Proton prefix (app 209120) or a
  Community install, unpack the Ember package into `drive_c`, and either point the game's entry at the
  launcher or add a non-Steam shortcut with Proton and all pictures. XD wires the .ico into the launcher
  and installer later (XD owns those files).
- **Release update (2026-11-10, after HOOKS).** For the 1.0 line: the zip carries `linux/` (both scripts and
  LINUX.md; package.ps1), and the script run from there installs that package; a Community copy is found under
  `~/Games`, `~` or `/run/media` when Steam has no 209120, and goes in `SFxT-Ember` beside the game's folder (never in
  it: the package's xlive.dll would replace the game's XLLN one); `SFTK.exe` is named by its hash and retail 1.0
  (`cfd1fe88`) refused; `--patch-reference` reaches the launcher's Ember SFxT Patch; a running Steam is closed (Game
  Mode: `steam-launcher.service`) and started again, `--keep-steam` keeps the old manual-steps path; the game
  running stops it; a Flatpak Steam gets the `flatpak override` line; the shortcut's `steam://rungameid/` and the
  log folder are printed. `scripts/linux/install-sfxt-ember.desktop` (the Deck's double-click installer, as SF4
  Ember's) fetches the two scripts from the nightly release, which attaches it too. CI runs the Linux tests. The Deck
  run is install, boot, one room against the test PC.
- **Tests.** `python -m py_compile`, shellcheck if available, a dry run against a fake Steam tree
  (`tests/linux/fake-steam/`), a read-only check on the Deck (no writes to its shortcuts).
- **Game:** no.

#### CR: Crash and problem capture with symbols (wave 4, after SC2; Bugsink back in scope)
- **Files.** `src/sfxt/Reports.*`, `src/xlive/core/Crash*` (new), `scripts/upload-symbols.ps1`,
  `scripts/package.ps1` (symbols zip), the bridge (`rust/sfxt-bridge` panic hook), CI symbol upload.
- **What.** Every dump debuggable: crashpad minidumps for the game process with the sidecar, Ember
  xlive.dll and launcher PDBs uploaded per build (debug-id checked, as `fraccie/pdb-identity`), the bridge's
  PDB and panic reports. Catch everything possible in this version: unhandled exceptions, the hang
  watchdog (inside a stuck update only), GGPO asserts, desyncs (both peers' state dumps), pure virtual
  calls, CRT invalid-parameter, `abort`/`std::terminate`, out-of-memory, xlive API misuse the game
  triggers (an unexpected ordinal or argument), bridge panics and exits. Each report carries the logs
  (sidecar, xlive, bridge) and the build/version/game hash.
- **Tests.** A crash self-test switch (`SFXT_CRASH_TEST=<kind>`) per kind; the report reaches a local
  Bugsink-compatible sink in the test (no network), with a symbolised stack in a manual Bugsink check.
- **Built (pkg/CR, 2026-11-10).** `Reports.cxx`: crashpad (and `crashpad_wer.dll` for fast-fail) for unhandled
  exceptions in the game process; its own minidumps (`src/xlive/core/CrashDump.hxx`, header-only, written from a thread
  of their own) for a pure virtual call (ours and the game's CRT), `abort`/`std::terminate` (SIGABRT), the CRT's invalid
  parameter (reported, then the call returns EINVAL), `operator new` failing (a 4 MB address-space reserve released
  first), the hang watchdog (the stuck thread's registers in the dump's exception stream) and GGPO's assertion; a
  desync's event carries this side's DESYNC block (`extra.desync`, tags `desync_battle`/`desync_frame`; each peer sends
  its own, `scripts/desync-diff.ps1` takes two event JSONs); xlive misuse (`src/xlive/core/Crash.*`: an I/S export's
  invalid-argument result, once per export, sent through the sidecar's `SfxtReportProblem` export found by name; an
  ordinal the game asks `GetProcAddress` for that Ember's xlive.dll lacks, by a hook); the game's own
  `SetUnhandledExceptionFilter` is kept out once crashpad is in. The launcher writes its crash's dump and note to
  `<data dir>\reports\pending` (and a note when the game died on an NTSTATUS before the reports were up); the bridge's
  panic hook writes its own dump there (the 32-bit sidecar cannot dump the 64-bit bridge) and prints `PANIC` (I5); the
  sidecar sends pending ones at start and at a `PANIC` line, and reports a bridge exit it did not ask for. Every event:
  tags `kind`, `commit`, `run`, `game_sha`, `game_build`, `lobby` (hooks|flow|player), `room_size`, `xlive`, `instance`;
  extras `log` (sfxt.log), `xlive_log`, `bridge` (its last 400 lines but RTT), `launcher_log`, `memory`, `stack` (the
  frames, for a report without a dump). A crash's logs follow at the next start (`last run crashed`, with
  `crashed_run`). Symbols: `scripts/package.ps1` zips every shipped .exe/.dll with the PDB it names, each pair checked
  by debug id (`scripts/PdbIdentity.psm1`: the PE's CodeView GUID/age against the PDB's info and DBI streams), and
  `symbols.json`; `scripts/upload-symbols.ps1` checks them again and runs `sentry-cli debug-files upload`; nightly.yml
  and release.yml run it with the secret `SFXT_BUGSINK_TOKEN` (the nightly goes on with a warning without it, a release
  stops). The bridge's release profile has line tables and `/PDBALTPATH`. Tests: `tests/reports` (SfxtCrashReports:
  every kind to a sink in the test; SfxtXliveMisuse; SfxtPdbIdentity), cargo tests in `panic.rs`.

#### FB: Fast boot (wave 3, after SC1 in the Sidecar/Match chain; spec `FAST_BOOT.md`)
- **What.** `SFXT_FAST_BOOT` (default on; the launcher writes the player's setting to `sfxt.env`; the
  e2e harness always sets 1): FlowRowHook (C 0xBD2900) swaps "AutoSave -> Next" for "Opening -> Next ->
  Title" (no logos, no opening; the AutoSave notice stays); one injected Start on the first pad with a
  device at the title (TitleWaitHook + C 0x9F7870), never skipping the save load; a checked 2-byte patch
  at C 0x9F80DF freezes the attract countdown. Optional: log each dialog id (C 0x9E03A0) for the harness.
- **Tests.** Main menu within 25 s (`fastboot:` lines + a shot); idle on menu and title starts no demo;
  `SFXT_FAST_BOOT=0` restores the stock boot; fresh profile still reaches "create new save data";
  a gamepad on pad 2 still drives the menus after the injected Start.
- **Game:** yes.

#### FLOW: Room to lobby in one go, benchmark rank, the NET_0303 dialog (from the owner's first try, 2026-11-08)
Evidence: `D:\sfxt-re\tmp\e2e-runs\20261108-2112-fastboot\2-seeded\data\sfxt.log` (Ember xlive reached the
game's own Online Battle for the first time: `NetworkMode -> OnlineBattle`).
- **Room then lobby.** Creating (or joining) an Ember room ends at the main menu (`room: native public`,
  overlay closed); the player must then find the online item. Go straight into the game's Online Battle
  lobby after create/join (host: create the player match; guest: search/join the host's session), so one
  action takes the player into the lobby.
- **Benchmark rank.** The online item first shows `ID_DLG_WARNBENCH` ("benchmark your PC") because the
  computer rank is 0 (RX3: u32 at C `0x11C1614`, 0 = not benchmarked, 1..5 = A..E; lobby filters treat 0 as
  5). The sidecar sets it once to a rank (and saves it the game's way, RX3's save offset) when it is 0, so no
  player hits the dialog; a player can still run the game's benchmark.
- **ID_DLG_NET_0303** shows right after entering Online Battle: find its text and cause (dialog table, the
  xlive call or state before it) and answer it so the lobby opens.
- **Tests.** Real game: room create -> lobby with no extra input, no benchmark dialog, no NET_0303.
- **As built (FLOW, 2026-11-08).**
  - **NET_0303.** Its text (`patch\ENG\ui\message_box\message_box.m4s`) is "Disconnected from Games for Windows -
    LIVE." It is NetworkMode::RootEvent's `IOnlineStateListener` (subobject +0xBC, vftable C 0xE0CDB8) vf2 (C
    0xAD0520 -> 0xAD01F0 with 1; vf1 is NET_0001), which then Transits `Prev`. `OnlineStateNotifier_XLive` (vftable
    C 0xE42A7C) calls it from its tick (vf8, C 0x7A8210) when a check times out: the tick compares the time against
    the timeout **before** it looks at the answer's `bFlags & 2`. ONLINE BATTLE's enter (C 0xA86A70, the call at
    0xA86F5B) starts that check (vf3, C 0x7A82C0) with delay 0 and timeout 0, so with Ember's immediate "contacted"
    service answer every tick after the start's own frame fired it. The cause is the answer existing at all: when
    `XNetQosServiceLookup` (its only caller is 0x7A82C0) fails, the check is not armed. Ember's xlive now fails it
    (`WSAEOPNOTSUPP`, no answer written; XLIVE_API §7). A lost room still shows as the sessions' TCP disconnects.
  - **Guest search before the host's record (ROOM-BATTLE, 2026-11-10).** The host's `lobby open` line can reach a guest
    before its SESSION_PUT (test PC run `20261109-2340-room-battle` r7: 0 results, `ID_DLG_NOB_0003`, the guest stuck).
    Ember's xlive now holds such a search pending until the room host's record arrives (at most 10 s): XLIVE_API §6.2.
  - **Benchmark rank.** `instance::RankToSeed`: at the first main menu a rank of 0 becomes 1 "A" (`SFXT_BENCH_RANK`
    still wins; a player's own result stays). The game stores it with the screen-settings hash at its next save
    (SAVES.md); `save.dat` is never written by Ember.
  - **Room then lobby.** `LobbyFlow.hxx` (rules, `SfxtLobbyFlow`) and `OnlineLobby.cxx` (game side). Host or join in the
    room overlay (or `SFXT_ROOM`) arms it; once seated the overlay closes, the main menu gets Confirm on LIVE Battle
    when the cursor is known to be there (the overlay was opened from that item, or Down, Down, Confirm from Arcade at
    the first main menu after boot; otherwise the player picks it), `NetworkMode Launch Init` takes the invitation
    entry's `NM_OnlineBattle Launch Init` row (the LIVE BATTLE menu is skipped, as for an invitation), and in ONLINE
    BATTLE (its poll task C 0xA84170 is hooked) the room host calls the menu's own IListener vf4 Create Endless and a
    guest, after the host's `lobby open` line (I8), vf3 Search Endless and then vf10 with result 0, each with the
    save's own Endless settings (save data +0x7C create, +0x6C search: what the windows pass when nothing is
    changed; defaults C 0xB058F0). The menu's poll (0xA84170) Transits to `EndlessBattle` by itself once the session
    exists. Community only (OnlineBuild's FLOW columns); `SFXT_AUTO_LOBBY=0` turns it off.
  - **Verified (test PC, 2026-11-09, `D:\sfxt-re\tmp\e2e-runs\20261109-flow\testpc\run1`).** Fast boot, `SFXT_ROOM=host`,
    no press after the boot's DLC notice: seated, Down, Down, Confirm, `NetworkMode Init takes NM_OnlineBattle's row`,
    Create, `EndlessBattle Launch Init`; `lobby: in the Endless lobby as host, 22.6 s after the room` (shot `lobby.png`:
    ENDLESS BATTLE, HOST, rank A). No `ID_DLG_WARNBENCH*`, no `ID_DLG_NET_0303` (`XNetQosServiceLookup -> 10045`).
    That save already had rank A, so the 0 -> 1 default ran only in `SfxtSidecarInstance`. Not yet run: the overlay
    path (Confirm on LIVE Battle) and a guest's search and join (needs two games: M1).
  - **Review fixes (FLOW, 2026-11-09).** The room host's flow leaves `InLobby` for `LeftLobby` on the lobby's own
    `EndlessBattle Transit Prev` (`Leave this lobby?` Yes, `ID_DLG_NOB_0100`, which starts on No) or on any row of a
    screen outside the lobby's subtree (`OnlineBattle`, `OnlineBattleMenu`, `NetworkMode`, `NM_OnlineBattle`,
    `NetworkMenu`, `MainMenu`), so it stops saying `lobby open`; a new room arms it again. The flow is armed in
    `StartNativeRoom` once its bridge runs (the overlay's Host/Join and `SFXT_ROOM`; not a direct room or a failed
    spawn) and ended in `NetLeave` (also a lost peer's leave). The default computer rank needs Ember's native online.
    The menu pad masks (Confirm 0x40, Back 0x80, Up/Down, the d-pad 0xF) are defined once, in `MenuPad.hxx`.
    The guest's finder read was checked in fix11.i64: SessionFinder_XLive (vftable C 0xE417F8) vf7 is C 0x5CDC70
    `lea eax,[ecx+8]; retn` (thiscall, no hidden return pointer), and the game's own vf10 (C 0xA83E00) reads begin at
    +0 and end at +4 of its result, 4-byte session pointers: what `FinderResults` reads. Mixed builds: see I8.
  - **Verified (test PC, 2026-11-09, `D:\sfxt-re\tmp\e2e-runs\20261109-flowfix\testpc\run3`).** `SFXT_ROOM=host`: armed
    from `StartNativeRoom`, in the Endless lobby 22.7 s after the room; Back, Up, Confirm gave `flow: EndlessBattle
    Transit Prev` and `lobby: the host left the Endless lobby (EndlessBattle Transit Prev)`. Seen on the way (run1,
    run2), not FLOW's: Room.cxx's legacy `AutoRoom` still reads `SFXT_ROOM=host` and, about 2400 frames after boot,
    opens a legacy room over the native boot room (`room: hosting`); its `NetHost` restarts the bridge, which then
    fails (`AddrInUse`), and the room is left. Any `SFXT_ROOM` run longer than ~40 s meets it.

#### AUDIO: missing voices and audio problems (owner report, DEV, 2026-11-08 22:20)
- **Seen.** Audio issues and missing voices in the SC2 smoke instance on DEV
  (`D:\sfxt-re\tmp\sc2\inst1`, log `...\data\sfxt.log`; forced Versus, Ember xlive, fast boot, director override on).
- **Leads.** (1) With Ember xlive the game shows `ID_DLG_DLC_0000/0001` (also in the FB run): content/DLC queries
  are not answered, so DLC packs may not load; the owner's "unlock everything" decision needs Ember xlive to
  serve the content packages (XLLN served them from `XLiveLessNess\dlc\43430FA5`). (2) The sidecar's sound
  stubs (`g_stubSounds`, NetSimUpdate) after SC2/SC3's battle detection: they must be on only inside a netplay
  battle's simulated frames. (3) Several test instances on one desktop.
- **Experiment (test PC, one instance each):** stock game (game's own xlive, no sidecar) / Ember sidecar + the
  game's xlive (`SFXT_XLIVE=game`) / Ember sidecar + Ember xlive; in each: menu sounds, character select voice,
  a Versus round (voices, hit sounds, music). Log the sound Play calls and content queries per run. Fix the
  cause; add a test (content enumeration lists the DLC packs; stubs off outside netplay frames).
- **Done (2026-11-09, branch pkg/AUDIO).** Runs on the test PC, logs and loopback recordings in
  `D:\sfxt-re\tmp\e2e-runs\audio\` (`base-*` = before, `fix-*` = after; `SFXT_SOUND_LOG=1` logs every Play/Stop).
  - **Offline the sound is the game's own.** With the sidecar and either xlive, every Play of an offline battle goes to
    the Actor (`base-gamexlive`, `base-emberxlive`, `fix-versus`: only `play real`). Menus do not use the battle Actor.
  - **The lost voices: replays outside a netplay frame.** The SC2 smoke ran the sync test (`SFXT_GGPO=8`) or the lab
    (`SFXT_LAB=8`), whose replays were "outside netplay": a replayed Play was dropped, while the restore had already
    stopped the live pass's sound. Every sound started in a replayed frame was cut at once (`base-synctest`: the intro
    voice `cat 10 a 9 b 0` played, stopped, then `play dropped`; 15 of 43 Plays dropped). In two-peer netplay the
    frames before FIGHT were stubbed but never synced, so their sounds (intro voices) were silent until FIGHT, then
    started late.
  - **Fix.** `src/sfxt/net/SoundStubs.hxx` (pure, tested): stubs only inside a `SoundFrame`, an RAII scope around the
    simulated update (`NetSimUpdate`, which only netplay and lab battles run, from their first frame; and the sync
    test's whole `GgpoFrame`), not decided from game state, so nothing else can leave the stubs on. Each frame driver
    calls `SyncSounds` after it, and `EndNetplay` stops the stubs' real sounds and forgets the stubs where a netplay
    battle turns local (session dropped, ended or never opened, legacy disconnect or leave). A stub handle never
    reaches the Actor outside a frame (it reads as an ended sound, as the Actor answered one). `fix3-synctest`: no
    Play dropped, the intro voice plays once and is kept through the replays. `fix3-lab` (`SFXT_LAB=8`, stubs now in
    every replay): 549 stubs, none dropped, and `lab: frame 2830, 200 checks, 0 differ`, so the stubs replay
    deterministically.
  - **DLC.** `ID_DLG_DLC_0001` with Ember xlive was the compat stub's `XLiveContentCreateEnumerator` (it returned 1).
    Ember xlive now serves the install's licence packs (XLIVE_API §10a; 5350, 5355 and 5360 move from F to I, D23):
    `fix-synctest` mounts the ten packs, no `DLC_0001`; the first boot then shows the `ID_DLG_UNL_*` unlock notices.
  - **Tests.** `SfxtSoundStubs` (stubs only inside a frame, a replay keeps its sound, a stub handle outside a frame
    never reaches the Actor) and `SfxtXliveContent` (the loader's calls in order on made-up packs; the install's ten
    packs when it is on the PC), both label `unit`.
  - **Not covered.** No two-peer game run (one instance each, as asked): the pre-FIGHT sync is covered by the unit
    test and the sync-test run. The sync test still ends at FIGHT with `CHECKSUM MISMATCH` before and after (an SC2
    determinism item, not sound). Character-select voices were not reached by the scripted runs (the forced picks
    skip the select screens).
  - **Review fixes (2026-11-09, branch fix/AUDIO).** One `SoundFrame` in `NetSimUpdate` replaces the seven driver
    scopes, so every frame of a netplay or lab battle is stubbed from its first one (also an online battle's frames
    before FIGHT while its session is not open yet, and the lab's); `Frame` lost its `netplay` flag. The window is
    the pre-AUDIO one again: HudResync, Pace, `ggpo_idle` and SpectatorCheckpoint make real calls. The sync test's
    `GgpoFrame` keeps its own scope (its live update and fallbacks call `g_update` directly). New
    `SoundStubs::EndNetplay` (via `EndNetplaySounds`, which also clears the stub ring) stops the stubs' real sounds
    and forgets the stubs where a netplay battle turns local: `DropOnlineSession`, `EndOnlineNet`, the session-open
    failure, the legacy disconnect event, the peer-lost notice and `NetLeave`. Sync reuses its scratch vectors. Ember
    xlive logs `content: warning: no DLC packs in <root> (DLC characters stay locked)` when the folder is empty.
    Test PC runs in `D:\sfxt-re\tmp\e2e-runs\audio-fix\` (script `fix-run.ps1`): `lab` (`SFXT_LAB=8`): 0 `play
    dropped`, the frames before FIGHT now stubs (620 stubs, 469 replayed, 637 synced), `400 checks, 0 differ`,
    then 1 of 437 differs at the match's last KO (frame 5210, fighter bytes `+124`/`+28c8`); the AUDIO run
    `fix3-lab` had the same one (frame 5190, 1 of 436), so it is not from this change. `synctest`
    (`SFXT_GGPO=8`): 0 `play dropped`, the intro voice plays once and is kept through the replays, the known
    `CHECKSUM MISMATCH` at FIGHT. The real Plays left in a battle are the same actor's cat 1/2 `a 1` calls at round
    start and end, real in `fix3-lab` too, so they come from outside the battle update. **Not done: a two-peer run
    to FIGHT.** DEV may not run the game in this package, and one PC cannot hold a pair: the legacy room uses fixed
    ports 7000/7001 on both instances (`pair2`: the guest times out), and the native room seats both (`pair`) but
    no flow takes them to an online battle before M1/FLOW.
  - **Follow-up.** Generated DLC licence packs under `SFXT_DATA_DIR` through `ContentStore::SetRoot`, so a copy of
    the game without `XLiveLessNess\dlc\43430FA5` still unlocks the DLC characters.

#### PATH: direct LAN paths between the bridges (from the 2-PC M1 run, 2026-11-09)
- **Seen.** In `D:\sfxt-re\tmp\e2e-runs\20261109-0256-m1-2pc-run2` the two bridges (DEV hosting, the test PC
  joining) logged `connected: relay, ... rtt Some(81) ms` although both sit on 192.168.0.0/24. That was the only
  path line: nothing showed whether the connection later went direct.
- **Done (branch pkg/PATH).**
  - `quic_link::watch_paths` (host per guest, guest for its host) logs every change of the selected path with its
    rtt, `path to <peer>: <old> -> direct <ip:port>, rtt <n> ms (paths: ...)`, and direct paths opening or closing;
    the connect line names the path (`relay <url>` or `direct <ip:port>`). Formats in I5.
  - The ticket carries the host's private and loopback addresses (I5), the short code the same ticket (renewed
    with the addresses of the moment), so a LAN guest dials the host directly from the first packet. Public
    addresses stay out (Iroh's own lookup publishes only the relay; hole punching finds them after a connect).
  - The e2e harness runs the test PC's package from the fixed `<binRoot>\e2e\bin\i<n>` (emptied and refilled each
    run) and its preflight keeps one firewall rule there, `SfxtEmberBridgeE2e-i<n>` (inbound UDP, Private, that
    `sfxt-bridge.exe`), refusing to run when a block rule names it.
  - Players: the installer's task "Let the netplay bridge through Windows Firewall on private networks" adds one
    inbound UDP rule for its `sfxt-bridge.exe` through an elevated netsh (one UAC prompt; declined, nothing else
    changes; the uninstaller removes it). Every delete names the rule and the program (`name="SFxT Ember Netplay
    bridge" program="{app}\sfxt-bridge.exe"`), so it never takes out another install's rule of that name; a move
    to a new folder also removes the previous folder's rule (`WizardForm.PrevAppDir`), and `firewall-rule.txt` is
    only the flag that the uninstaller has a rule to delete (checked with netsh on Windows 11: name+program deletes
    only that program's rule, a delete that matches nothing exits 1 and the `&` chain goes on). The rule allows
    whatever `sfxt-bridge.exe` sits in that per-user folder, inbound UDP on Private networks only: the accepted
    trade-off. PLAYER_README "NETWORK" says what Windows shows otherwise ("Windows Defender Firewall has blocked
    some features of this app") and what Allow and Cancel do. The launcher is unchanged.
- **Proof, bridges only, no game** (`scripts\tests\bridge-lan-direct.ps1`, logs in
  `D:\sfxt-re\tmp\e2e-runs\20261109-lan-direct\`): host on DEV / guest on the test PC, then the reverse.
  - `idonly-norule` (the old id-only ticket, the test PC bridge in a fresh folder without a rule, as in run2): both
    directions start on the relay (72-84 ms) and switch to `direct 192.168.0.x`, rtt 0 ms, within the first
    seconds. So run2 most likely went direct too, unlogged.
  - `baseline-norule` (new ticket, no rule): a test PC guest dials DEV directly from the start (DEV's Private
    profile is off); a DEV guest of a test PC host starts on the relay (inbound blocked) and switches to direct.
  - `with-rule` and `final` (new ticket, the rule): direct from the connect line in both directions, rtt 0-1 ms.
- **TICKET** (owner, 2026-11-09, from `D:\sfxt-re\tmp\e2e-runs\20261109-0509-m1-2pc-run3and4`): the host's ticket
  listed DEV's Hyper-V Default Switch (WSL) address 172.28.176.1 before the LAN's 192.168.0.57, and the bridge printed
  `CODE-ERROR short_unavailable`, so the room showed the long ticket and the sidecar said nothing on the room screen.
- **Done (branch pkg/TICKET).**
  - Why the code failed (most likely; the service's own counters are not visible from here): the service was up
    (curl and the run's own `sfxt-bridge.exe` stored codes again at 06:24 local time); the bridge logs on DEV show
    every host from 05:10 to 05:31 failing and every one from 05:38 succeeding, i.e. a limit that lapsed. ember-short refuses a store with 429 once one network address holds 16 live records (2 h each), and nginx
    rate-limits `/s/` to 30 requests a minute; DEV and the test PC share the home address with the e2e hosts and every
    package's `network` tests over real Iroh, each of which stored a fresh code. The bridge turned every non-2xx into
    `short_unavailable`, gave up on the first failure and logged nothing, so the cause was not visible.
  - `short.rs`: `short_busy` for 429/503, the HTTP status or connection error on stderr (`room code: the room code
    service (ember.fraccie.be) answered 429 Too Many Requests, retry after 60 s (...)`), the host keeps trying and
    prints `CODE` when it gets one (I5), a guest asks 3 times. One loop (`short::host_code`) for the native and the
    legacy host. Unit tests against a loopback stand-in for the service (429 then 204, 503 then 404, no listener).
  - `quic_link::Places` (netdev, the crate Iroh's netwatch already builds): the ticket's order in I5, so DEV's ticket
    is now `<id>@192.168.0.57:p,172.28.176.1:p`.
  - Room screen: a host without a code shows under its ticket why (busy, or the service cannot be reached) and that a
    code replaces it once the service takes one (`NetCodeNote`); a joiner's status says the service is busy (try again
    in a minute) or unreachable, and a code error before `LINK` no longer reads as "bridge too old".
#### UNLOCK: the notices before the main menu, and deterministic e2e saves (from the 2-PC M1 run 3, 2026-11-09)
- **Seen.** On a save's first run the main menu showed `ID_DLG_UNL_0011` ("A new title has been unlocked") right after
  `fastboot: main menu`; it took FLOW's Down, Down, Confirm and the host landed on Versus
  (`D:\sfxt-re\tmp\e2e-runs\20261109-0509-m1-2pc-run3and4` run 3, M3 clean attempt 1). The e2e saves were whatever the
  runs before had left in the real Documents (`SFXT_SAVE_XUID=online`, SAVES.md recipe B).
- **Done (branch pkg/UNLOCK; `NOTICES.md`).**
  - The dialog manager and the main menu's notice chain read in both builds: `OnlineBuild::dialogManager` (C 0x40C6B0 /
    S 0x4168A0) and `mainMenuReady` (C 0x9F2A30 / S 0x9F7190, where the chain ends and the main menu takes input).
  - `MenuNotices.hxx` (rules, unit test `SfxtMenuNotices`): every first-start notice by id and buttons: SRG_0102 Yes,
    GAM_0100 No (Back), GAM_0101, TU1_DLG_*, UNL_*, DLC_0001/0004/0100 OK, the ones with no buttons close by
    themselves, the rest is the player's. While FLOW owns the main menu's pads (`Flow::AnswersNotices`) the box shown
    is answered once it has been idle 20 frames, retried after 90, three presses at most.
  - FLOW presses on the main menu only once it takes input (the `mainMenuReady` hook, no dialog busy, 300 frames);
    its 30 s main menu budget starts there. The dialog log (`dialog: <id>`) is on without fast boot too; the main
    menu's line is `menu: the main menu takes input, <x> s after the start (dialogs since the last main menu: ...)`.
  - Saves: `SFXT_DOCUMENTS=instance` (I11; SAVES.md recipe A, done in the sidecar: SHGetFolderPathA/W CSIDL_PERSONAL
    -> `<SFXT_DATA_DIR>\documents`, `sidecar: documents <path>|player`). The e2e harness sets it with
    `SFXT_SAVE_XUID=offline`, checks the line in preflight, and copies the save seed (`matrix.json` `saveSeed`,
    `-SaveSeed <dir>|none`) into each instance, the test PC's too; `Save-E2eSeed.ps1` makes the seed from a first-start
    run. The guide's first start: `docs/guides/FIRST_START.md`.
- **Verified (test PC, `D:\sfxt-re\tmp\e2e-runs\20261109-unlock`, NOTICES.md §6).** A fresh save (`-SaveSeed none`) goes
  from boot to the Endless lobby with no input: save created, tutorial declined, the patch note and seven unlocks OKed,
  then LIVE Battle (35 s after the room with one press per notice; runs fresh2 and fresh3). The seed made from it (`past-unlock`) boots
  with no first-start notice and reaches the lobby 20.8 s after the room.
- **Not run:** a 2-PC M1/M3 run on the seed (DEV's game is the owner's: needs the 2P lock window); a save with
  `UNL_0011` itself (it comes after online play; the same rule answers it).
#### HITCH: slow battle frames, and no file or pipe I/O on the game thread (from M3 r2, 2026-11-09)
- **Seen.** DEV (the host) had battle updates of 479 ms and 515 ms in the loss-2 cell with 0 rollbacks and nothing in
  sfxt.log saying why (`D:\sfxt-re\tmp\e2e-runs\20261109-0841-m3-2pc-r2`, `compare-loss-2.txt`: `slowest_ms` 515.6;
  the 15 s window lines: 479.2 ms, rift -8.33, then 515.6 ms). The sidecar wrote and flushed every log line on the calling
  thread, read up to 8 MiB of log for a problem report on it (a desync, every room match's end), wrote state dumps
  and the legacy bridge's stdin there, and opened press.txt there every 15 frames (SFXT_PRESS).
- **Done (branch pkg/HITCH).**
  - `net/FrameProfile.hxx` (plain, `SfxtFrameProfile`): a battle frame (one battle System::Update's start to the
    next's) in parts that count only their own time; `Hitch.cxx` times them with QueryPerformanceCounter on the game
    thread only: sim and resim (`GameUpdate`, every call of the game's update), GGPO's save and load callbacks,
    `ggpo_idle`, the input calls and `advance_frame`, the sound sync, EmberNet's calls (link), Log, state dumps;
    between updates the overlay, Present and the frame limiter. A frame or update of `SFXT_HITCH_MS` (50) or more gets
    the I10 `hitch:` line, 20 per battle System then one every 2 s. Inside a simulated frame a timer only adds integer
    ticks (no floating point, no game state).
  - `AsyncWriter` (`SfxtAsyncWriter`): the log is written by a thread of its own (CRLF as before; a 32 MiB queue, a
    `log: <n> lines dropped` note past it); crash, pure-call and GGPO-assert paths flush it on their own thread, the
    process detach without waiting. Problem reports and state dumps run as jobs on that thread after the lines
    before them (a dump's text is still made on the game thread, while its objects live). The bridge's stdin has its
    own writer (closed after its queued lines). press.txt is polled by a thread of its own. The hang watchdog only
    copies the registers and the stack while the game thread is suspended, and logs after it runs again.
- **Verified (test PC lab, `D:\sfxt-re\tmp\e2e-runs\20261109-hitch-lab\testpc`, SFXT_LAB=8 with SFXT_EXTRA).** lab20
  (`SFXT_HITCH_MS=20`): 3 lines (the intro's load, the lab's first-fight setup 45.4 ms, a check frame 21.8 ms with
  `resim 4.9 (8 frames)`), 500 checks, 0 differ. lab10 (10 ms, so every normal frame is slow): `limiter 15.x` on each,
  the gate's `119 more slow frames not logged`, 700 checks, 0 differ. Log on disk CRLF, the presses taken.
- **Not run:** a 2-PC M3 cell with the new lines (the main session's); the 479/515 ms frames' cause is for that run's
  `hitch:` lines to name. xlive.dll's own log (one WriteFile per online-ordinal line, no flush) is unchanged (S0 file).

#### DELAY: the auto input delay sees the real member-to-member round trip (from the M3 2-PC round 2, 2026-11-09)
- **Seen.** In `D:\sfxt-re\tmp\e2e-runs\20261109-0841-m3-2pc-r2` every impaired cell (up to 150 ms + 30 jitter one way)
  logged `delay 2 (auto, worst ping 0 ms)` before the battle and `net: 15 s: ping 0..0 ms` throughout (150-30-3: 1265
  held frames, rollbacks 7 deep). The MEMBER rtt was the sum of the QUIC hops (`connected: direct ..., rtt 1 ms`):
  the impairment sits above QUIC, so QUIC never sees it. GGPO's own ping cannot stand in (its peers are the bridge's
  loopback ports, and the online session never fed the `net: 15 s` window at all).
- **Done (branch pkg/DELAY).**
  - Bridges: I3 PROBE (above) every 250 ms per member through the impaired path; the round trip goes to the xlive in
    MEMBER (I2) and to stdout as `RTT <s> <ms>` (I5) once a second. Router (`update_pair_rtts`): a measured pair beats
    the hop sum. Hub: the same two legs drawn per pair without packets. Impairer: `probe` (I7 note).
  - Sidecar (`net/BattleNet.hxx`, PL): one channel, the MEMBER rtt (sampled once a second); the `RTT` lines are for
    bridge.log and `tests/rtt.rs`, and the sidecar skips them. A measured member's MEMBER rtt never falls back to the hop
    sum: the host's router keeps its measured pairs, and a guest holds its last measure (`told`) while its 2 s window
    has none (before the first pong, or under heavy loss, when about 1 window in 10 at 50 % loss each way has no
    surviving pair). Accepted: during a probe outage the held value is sampled as fresh, so the battle's wait below
    does not sit the outage out. A battle re-measures: from `Begin`, the delay takes each
    fighter's samples since the battle began, and the session waits for them up to `kFreshRttWaitMs` (1.5 s, during
    the intro: `TakeDecided(nowMs)` gives a ready plan only once `FighterRttsFresh` holds, an invalid one at once)
    before DelayChoice's unchanged formula `clamp(1 + (worst median + 16) / 34, 2, 4)`.
    The `netplay: online battle` line says whether it was measured since the battle began.
  - HUD PING and `net: 15 s: ping a..b` show the newest round trip to the slowest other fighter (0 ms counts as a value).
  - Determinism: nothing inside a simulated frame changed; the delay is GGPO's local frame delay, chosen before the
    session opens, as before.
- **Tests.** `SfxtBattleNet` (the battle's own samples and the wait, a rejoin);
  cargo: `probe.rs` units, `impair.rs` probe draws leave the datagram draws alone, `tests/route.rs`
  `a_measured_round_trip_replaces_the_hop_sum`, `tests/rtt.rs` (host 40+10 jitter / guest 60 / guest 0 over real
  bridges: RTT and MEMBER 100-110 ms, the relayed guest pair 60, `!impair` mid-room followed; the hub's 30+80 = 110).
- **Not run:** the 2-PC M3 matrix again (the main session's).
#### SKEW: the online battle's first GGPO frame on every fighter at once (from the 2-PC M3 run r2, 2026-11-09)
- **Seen.** `D:\sfxt-re\tmp\e2e-runs\20261109-0841-m3-2pc-r2`, cell 50-10-1 (i0 DEV host, i1 test PC guest, delay 2):
  each machine steps GGPO from its own FIGHT (the intro runs locally); the guest's came first, it ran into the
  prediction limit (`net: holding frame, ggpo code 4`), held 20 frames and stayed ~3 frames ahead (`net: timesync, 3
  frames ahead at frame 23`), which the pacer repays only slowly after a stall: deepest 6 against §4.3's 5 in the first
  15 s, 3-4 after.
- **Done (branch pkg/SKEW).** `src/sfxt/net/StartGate.hxx` (header-only): a fighter steps its first frame (its first
  input goes out), then holds the second until every live remote fighter's first input is in
  (`NetSession::FirstInputsIn`: each remote's last input in, from GGPO's frame advantage and ping toward it, since
  GGPO confirms N > 2 only on a peer's report) and half the worst round trip has passed since its own first frame
  (GGPO's ping, else the bridge's median at the open); 5 s timeout. The last machine to reach FIGHT waits one trip, the
  others open as its first input lands: all step frame 2 together. Spectators do not gate. The wait is no stall
  (not `held`), logged once as `net: start gate open after <ms> ms, <n> frames held (one way <ms> ms, ...)`; the pacer
  drops its samples as after a stall. The sidecar and the GGPO test run the gate through one call,
  `NetSession::StartGateHolds`. No frozen interface changed (I10 gains one `net:` line). TEST_PLAN §4.3: the first
  120 frames stay under the depth bound (the decision is written there).
- **Tests.** `SfxtStartGate` (unit); `SfxtNetSessionStartSkew2/2Host/2Near/2Lag100/3/4Spect1` (ggpo: real sessions,
  one fighter's FIGHT 30-700 ms after the others, lossless jittered links; the fighters stay ≤ 1 frame apart from the
  first frame and no rollback is deeper than the cell's bound) and `…StartSkew2NoGate` (the old start: 7 frames apart,
  20 held, 7-deep, as in the field). The mesh test gained `--start-late`, `--no-start-gate`, `--intro-ms`
  (default 500: the sessions idle as through the intro), `--max-depth`, `--max-skew`, `--min-skew`. Review fixes:
  `…StartSkew2LostFirstInput` (`--drop-first-input`: the first GGPO Input message with input dropped in each
  direction; ≤ ceil(L·60/1000) + 2 frames apart and opened on the inputs, `--expect-aligned`), and with two machines
  every gated tick checks `FirstInputsIn` against GGPO's confirmed frame.
- **Not run:** the game (the two-PC re-run of the M3 cells is the main session's).

#### ROLLBACK-ONLY: every online battle on GGPO, a battle that cannot open is cancelled (owner, 2026-11-09)
- **Why.** PIVOT_SF4_STYLE.md: rollback is always on in an online battle, with no `SFXT_ONLINE_ROLLBACK` switch and no
  fallback to the game's delay/lockstep netcode; if the rollback session cannot open, the battle does not run and the
  player is told why.
- **What changed.**
  - I9: the director override hooks are attached in DllMain as before and active on every online director while
    EmberNet is present (`net::OverrideActive(online, emberNet)`); the switch, `OnlineRollbackEnabled` and
    `online::RollbackSwitch` are gone (the netplay pump, the battle step and the overlay pump ran only with it).
  - Cancel (`net/NetLines.hxx` `bcancel`, `net/BattleNet.hxx` `Cancel`/`Cancelled`/`PlanCancelReason`/`CancelNotice`,
    `Sidecar.cxx` `CancelOnlineBattle`): no seat, an invalid plan (`member` when a member was left out at the plan's
    timeout), no layout or a GGPO session that does not start cancels the battle; the finder sends `bcancel <n> <why>`
    and every member whose newest `bslots` from it is that battle cancels too (also after its own session opened: it is
    closed). A cancelled battle never takes player input (every slot on zero pads, as the intro before the plan) and
    is ended the game's own way on its next battle update (`online::EndBattleNoContest`, OnlineBattle.cxx): Battle
    Progress (System+0x0C) +0x3B0 = -1 (no winner), +0x3AC = 1 (decided), and the scene flow (System+0x24) request
    +0x38 = 2 (leave the scene). EndlessBattle::BattleEvent's FLOW task (C 0xAA0030) then runs XSessionEnd and Transit
    `Next`: EB_Battle -> EB_Lobby (sfxt-re, Hex-Rays on fix11, 2026-11-09, static only; addresses in the comment there).
    The HUD shows `Match cancelled: <why>. Back to the lobby.` for 15 s and the log has `net: online battle <n>
    cancelled (<why>) ...`; if the System has no Progress or flow, the battle stays on zero input until it is gone.
  - Removed: the native bot (`online::BotSlots`: SFXT_BOT feeding the native exchange), `NativeChecksum` and the
    `net: native` lines, the tracker's checksum points, the native summary line and the `netcode native` start line
    (the start line always says `netcode ggpo`); the `g_peerLost` "rollback session did not open" / "member does not
    run online rollback" notices (the battle used to run locally after them); lobby::Pump's own line reading (the
    battle pump reads EmberNet's lines always). An online battle outside Ember's xlive (`SFXT_XLIVE=game`) is the
    game's own and is not logged as an Ember battle.
  - e2e: no `netcode` per scenario and no `SFXT_ONLINE_ROLLBACK` in the instance env; the native-only scenarios
    (`three-spectate`, `four-endless`, the native `drop-mid-battle`) and the duplicate `m3-2pc` are gone,
    `drop-mid-battle-ggpo` is `drop-mid-battle`, `two-hub`/`two-pc` are M1 (room -> lobby -> rollback battle). The
    verdict no longer reads native sums (`nativeSumsRequired` is gone), fails a battle whose start line is not
    `netcode ggpo` (`<i> battle <n> netcode`) and a cancelled one (`<i> battle <n> cancelled`), and judges D21 on every
    run.
- **Tests.** `SfxtNetLines` (bcancel format, round trip, malformed), `SfxtBattleNet` (an invalid plan and a fighter
  without rollback cancel with their reasons; a session that does not open on one member cancels the others and the
  spectator; a cancel ends with its battle's `bend`; one for an older battle or from a member gone does not count),
  `SfxtDirectorOverride` (active on every online director under EmberNet, no switch), `SfxtOnlineBattleLog`, the
  verdict cases (`netcode` and `cancelled`).
- **Not run:** the game. The no-contest end is from static analysis: an in-game check (a forced cancel, e.g. a guest
  on an older sidecar that sends no `bslots`) must show the HUD notice, `XSessionEnd`
  and both members back in `EB_Lobby`. Unknown: how a no-winner end moves the lobby's winner-stays queue; the
  MatchOver notifications (Progress+0x59C) are not sent.
#### EMBER-UI: SF4 Ember's Online Play UI on SFxT's room (PIVOT_SF4_STYLE, clarified 2026-11-09)

SF4 Ember's own shell (`ApplicationShell` in the submodule's `sf4e_ui`: Online play, Create, Join, Public rooms, the
room board with its full-width table cards, Settings, MenuNavigation and ControllerNavigation for pad and keyboard)
in SFxT's red (`ui::UseLook`, `v2::SetPalette`), over SFxT's room model (`src/sfxt/room`, from fix/ROOM, I12). The
model is SFxT's, not SF4 Ember's `session::RoomModel`: SFxT's is one table with 2-4 seats (1v1 with a line, 2v2 with
four humans), host-authoritative over the bridge's room lines; SF4's is eight 1v1 tables over its own Iroh room,
tournament bindings and terminal receipts, with no 2v2. The glue maps one onto the other (`ember::SnapshotOf`).

- Reused (submodule, pinned `sfxt-v2-ui` = sfxt-v2 + one commit, local, not pushed): the whole shell. The commit adds
  only what a port needs: `ShellView::hiddenRows` (rows a port has no use for: Home keeps Online play and Settings),
  `ShellView::tableTeams` and `room::Rules::teams` (a Teams row, 1v1 or 2v2, in Create and Table options),
  `room::Table::partners` (P3 and P4 drawn as "& name" beside P1 and P2 on the table card), a port without Ember's
  fighter select shows its own seat as the room has it, `palette::Ember` follows `v2::SetPalette`, and Create's
  rules panel starts at the first rule row.
- New (SFxT): `src/sfxt/ui/EmberOnline` (the glue: ShellView from the room and the bridge, ShellActions back as room
  asks and `native::Effect`s; the host starts a full, ready table as Ember's tables do), `src/sfxt/RoomLink` (the
  room on EmberNet in the sidecar), `RoomOverlay::DrawNative` (the shell in place of the native room screen),
  `DrawCurtain`, `lobby::Walking`, the lab (`SfxtUiLab`, every screen at 1280x720 and 1920x1080, the controller
  walk) and `SfxtEmberOnline` (unit).
- What the netcode side must provide (not in this package: Sidecar.cxx, OnlineBattle*, the GGPO and net code):
  1. `roomlink::Pump()` once a frame whether the overlay is open or not (the room's lines flow during a battle; today
     only `RoomOverlay::DrawNative` pumps it).
  2. A match from `roomlink::TakeMatch()` is the next online battle: its machines and slots are the battle plan (PL
     SlotMap), FLOW takes its fighters through the game's menus to it and everyone else spectates; its end goes back
     with `roomlink::Report(match, outcome, why)` (a side, draw, abandoned, or `Failed` with why the rollback session
     did not open). Until then the room's matches start and wait, and FLOW pairs whoever the game's lobby pairs.
  3. While `roomlink::Curtain()` (FLOW walking the game's menus for the room), the sidecar draws
     `overlay::DrawCurtain()` with the overlay closed, so the game's menu pads stay FLOW's and the player sees Ember's
     screens only. Today FLOW closes the overlay and the game's menus show.
  4. The picks from the game's own select into the room (`room::Client::SetPick`), when the room should show them.
- Files: `src/sfxt/ui/EmberOnline.*`, `src/sfxt/RoomLink.*`, `src/sfxt/RoomOverlay.*`, `src/sfxt/lab/SfxtUiLab.cxx`,
  `src/sfxt/room/*` (ROOM's), `cmake/sfxt_27_room.cmake`, `tests/ui/*`, `tests/room/*`, two lines in
  `src/sfxt/OnlineLobby.*` (the room lines first, `Walking`).
- Not yet: spectating in the UI (SFxT's room makes every non-fighter a spectator, which the board shows as watching,
  but Ember's watch picture is not wired); chat. (Settings on disk: SETTINGS below.)
#### SETTINGS: Ember UI settings on disk, the delay row on DELAY, the last room, no save yet (2026-11-10)

- **File.** `<data dir>\ember-settings.json` (I11 `SFXT_DATA_DIR`, `%APPDATA%\sfxt` by default: one per Windows user),
  `{"version": 1, "player": {...}, "lastRoom": "<code>", "hostedRooms": ["<code>", ...]}` (B165, Beta 14:
  `hostedRooms` is optional, the last 4 rooms this PC hosted, one per hosting session (its short code, or its ticket
  when it never got one), which Join warns about once; an entry that is not a room code (or a key that is not a list)
  is skipped with a `settings: hostedRooms ignored: ...` line, the rest of the file is read (`lastRoom` stays strict); `lastRoom` is dropped once
  its join found nobody or no such code, or its room closed for this guest, so Join offers no dead code; a public room
  that could not be joined fetches the list again; the version stays 1, Beta 13 ignores the new key). `player` is SF4 Ember's `PlayerPreferences` under SF4
  Ember's own keys, written and read with SF4 Ember's helpers from the submodule (`netplay/*Json.hxx`,
  `RoomPreferences.hxx`, `ButtonLayoutJson.hxx`, `ControllerMappings.hxx`, `InputDelayPreference.hxx`): the display
  name, the input delay (Auto or frames, Auto's style), Create's Public and room defaults, the controller interface's
  prompts, layer, mappings and button layouts, the interface and room board layout, speech. Saved through SF4 Ember's
  `json_file::Publish` (a new file, flushed, moved over the old one), on a writer thread of its own (newest wins), each
  time the shell saves its settings, the room's delay row changes or a join is made. Read once when the room is first
  used. A file that cannot be used (not JSON, no `version` or another one, a value of the wrong type or out of SF4
  Ember's ranges, `PlayerPreferences::Valid`) gives the defaults, the log says why
  (`settings: <file> not used: <why>; the defaults`) and the file is kept as `ember-settings.json.bad`. The first start
  takes the Windows user name, as before. A failed save is logged (`settings: not saved: <why>`) and Settings say so.
  SF4 Ember's `SettingsStore` (its `settings.json` launcher/overlay sections) is not used: its document is SF4
  Ember's launcher's, and SFxT's launcher has no settings of its own.
- **Delay.** Ready and the room's delay row (Table options, `ApplyDelay`) carry the player's choice to the room
  (I12 `ready <delay>`: Auto 0, else the frames; SF4 Ember's fixed 0 plays at 1, the room's 0 being Auto). A room this
  machine creates plays each fighter at their own delay (`room::DelayPolicy::Own`; Shared only when Create's defaults
  say so: SF4 Ember's `roomDelayPolicy`, Create's row hidden), so the choice counts; before, every room was Auto. The
  sidecar's DELAY takes it: `RoomInputDelay()` (Room.cxx) is the legacy room screen's choice, else
  `roomlink::InputDelay()`, the running match's delay for this machine (`ember::MatchDelay`: Own its machine's choice,
  Shared the highest fixed one, Auto 0), as `net::ChooseDelay`'s room choice under `SFXT_DELAY`. The table's Check
  connection row is hidden (SFxT's room makes no recommendation; Select on the delay row changes nothing).
- **Last room.** The last code joined (Join, a public room) is kept; Join opens with it in the box (SF4 Ember's room
  link row: the player checks it and joins).
- **No save yet (FIRST-START).** While `<Documents>\CAPCOM\SFTK\savedata\1000100010001000\save.dat` is missing (any
  user's folder with `SFXT_SAVE_XUID=online`; Documents as the game sees it, the instance's with
  `SFXT_DOCUMENTS=instance`), Create, Join and Public rooms wait and the room screen says to finish the game's first
  start (`native::Inputs::blocked`, as the expiry does; looked at every 2 s until the save is there). A room opened at
  boot (`SFXT_ROOM`) is not held. The log: `room: no save yet under <folder>: rooms wait for the first start`, then
  `room: the game's save is there`.
- **Files.** `src/sfxt/ui/EmberSettings.*`, `src/sfxt/FirstStart.hxx`, `cmake/sfxt_29_settings.cmake`,
  `tests/ui/ember_settings_test.cxx`, `tests/ui/settings.cmake` (`SfxtEmberSettings`, unit); `src/sfxt/ui/EmberOnline.*`,
  `src/sfxt/RoomLink.*`, one line in `src/sfxt/Room.cxx` (`RoomInputDelay`), the lab's screens `online-no-save`,
  `join-last-room`, `settings-input-delay`, `room-delay-row` (`SfxtUiLab`, `tests/ui/ui_lab_test.ps1`).
- **Not run:** the game. Not wired: the controller interface's rows that ask the runtime for a pad (pad setup,
  capture) do nothing in SFxT (the game reads its own pads); what they save in the preferences is kept.
#### HOOKS: the room enters the Endless lobby by direct game calls (2026-11-10; RE map `D:\sfxt-re\docs\LOBBY_HOOKS.md`)

FLOW pressed through the main menu and the ONLINE BATTLE menu. HOOKS calls what those menus call underneath, from the
pad hook (C 0x7A5F80, after the game's update, the game thread), so no menu shows and no press is made.
- **Host (seat 0).** Once the main menu takes input, the game's root and the session system are found and checked by
  vftable, and the session is idle in its reset state 0: Game_XLive vf2 (C 0x7BC340) with the 84-byte criteria ONLINE
  BATTLE's Create Endless builds from the save's Endless create settings (`lobby::EndlessCriteria`, C 0xA864D0 dword
  by dword; ADDRESSES.md "HOOKS"). Then, once the session is in state 2 and idle: the root launch as App_InviteAccepted
  (C 0xB36320) makes it, with a shown box closed in the same frame (dialog manager step 3), the root's abort (0xBA7B70)
  and Launch `Invitation` (0xBA7C50). Its row lookup (Game, Launch, Invitation) takes the invitation's own
  `Invitation Transit EndlessBattle` row (target NM_EndlessBattle; 0xAF5E60 reads only the row's target and fades), so
  the flow runs NM_EndlessBattle, OB_EndlessBattle, EndlessBattle and EB_Lobby with no menu among them. The launch is
  refused before the abort when that row is missing (a miss returns the empty row 0x132E360 after the child is gone).
  `lobby open` (I8) follows as before, at `EndlessBattle Launch Init`.
- **Guest.** After `lobby open`, `EmberNet_AcceptRoomInvite` (I6 addition; XLIVE_API §9.1): Ember's xlive posts
  XN_LIVE_INVITE_ACCEPTED and answers XInviteGetAcceptedInfo with the room host's cached session, and the game's own
  invite handler closes its dialogs, launches `Invitation`, searches the session by id (C 0xAE5B50, ordinal 5320),
  joins it and Transits to EndlessBattle. Asked again every 500 ms while xlive has no record of seat 0 (at most 15 s).
  The task's search, vf3 join and root launch fallback is not built: FLOW's walk already does that search and join
  through the menu, so it is the guest's fallback.
- **Fallbacks** (`lobby: hooks: fallback at <phase>: <why>`, then `Flow::WalkInstead`: FLOW's presses from the main
  menu): no root or session system 5 s after the main menu takes input, a session busy for 15 s or not in state 0 or 2,
  a create not in state 2 within 15 s, a launch refused before its abort (no root, no swap row), xlive without the export
  or never answering, an invite the game did not launch within 8 s, an invitation that went back (`Invitation Transit
  MainMenuBackToTop`). Past the launch's abort or the invite's `Invitation` row the main menu is gone, so a timeout there
  gives up: no `Invitation` row 3 s after the launch, no lobby 30 s after the row (host) or the invitation (guest).
- **Ready.** The room's fighters' Ready (ROOM-BATTLE's rule: every member of the match in the lobby) is the session's
  own vf26 (C 0x7BFC60), only once the lobby runs (LobbyEvent +0xA8 == 2, +0x8C0 == 1) and not while the local
  player's ready bit is set, every 2 s as before. It skips the lobby menu's check that this machine is one of the
  lobby's next two (0xAA8380), so the bit waits for the pairing. The lobby menu's Ready is the fallback (a vftable not
  as expected) and the `flow` entry's. Select, stage and battle are as before.
- **Switch.** `SFXT_LOBBY=hooks|flow` (I11, default hooks); `SFXT_TRACE_CREATE=1` logs every vf2 create's criteria
  (the menu's own with `flow`). Remove FLOW's walk once the runs prove the hooks.
- **Files.** `src/sfxt/LobbyHooks.*` (rules, `SfxtLobbyHooks`), `src/sfxt/LobbyCalls.*` (the calls),
  `cmake/sfxt_28_lobby_hooks.cmake`; `LobbyFlow.*` (the Direct stage, `WalkInstead`), `OnlineLobby.*` (wiring),
  `OnlineBuild.*` (HOOKS columns, Community only), `Match.cxx` (the pad frame, the per-row swap strings,
  `FlowRowExists`), `EmberNetClient.*`; xlive `core/Invite.cxx`, `Session.*`, `ApiUser.cxx`, `dll/EmberNet.cxx`,
  `xlive.def`, `include/EmberNet.h`, `cmake/sfxt_14_xlive_invite.cmake` (`SfxtXliveInvite`); e2e `matrix.json`
  (testpc-2/3/4 `SFXT_LOBBY=hooks`; lobby-pc FLOW with the trace), the room-battle flows, the dry-run expectations.
- **Not run:** the game (the test PC was busy, DEV is the owner's). Static only: every address in ADDRESSES.md
  "HOOKS". Unknown until the runs: that vf2 succeeds from the main menu before NetworkMode ever ran, that the launch's
  Transit row for a Launch lookup is taken, the title id the invite check compares (0x43430FA5 assumed), and what an
  early ready bit does to the lobby's queue. The run commands are TEST_PLAN §9.
#### 2V2: the room pairs the lobby, 2v2 as the game's team battle on four machines (2026-11-10; ADDRESSES.md "2V2")

The game's Endless lobby decides who fights: its host pairs the first two units of its queue (C 0xBAD270; a unit is a
member, or a member and its partner whose record follows it) into a matchup u32[4] (side 1 point, partner, side 2
point, partner), sends it (ch05 msg 12) and starts the battle once every matched player is Ready (C 0xBAD380). The
stage select gives each matched player a Battle::Setting record in matchup order (C 0xAA5240, a lone side padded only
in pair play), which is the director's slot order: four humans are slots 0..3. 2V2-FIX: a side has one slot per id of its side in the battle's matchup (1v1 1+1, 2v2 2+2, a team against a solo 2+1 or 1+2, LOBBY_HOOKS §11.1), so `room::SideOfSlot(slot, side0Slots)` takes side 0's count from the matchup (`room::Side0Slots`, `lobby::BattleMatchup`; logged `netplay: online battle <n>: slots 0x<m>, the game's side 0 is the first <k> ...`); three slots and no matchup fail the room's match. The GGPO player set already follows the record count (the director's D+0x4C humans; SlotMap takes three one-slot machines).
- **The room's pair (1v1 and 2v2).** Every member says its player id in the lobby's session (I8 `lobby player`). On the
  room's host (seat 0, the lobby's host) the queue fill is detoured: the game's own runs, then the room's matchup
  (`lobby::Pairing::Wanted`: the room's P1/P2, 2v2 P1+P3/P2+P4, by those ids) takes its place when the room runs a
  match, every fighter has said its id and is in the queue and not busy; else the game's stands (logged with why). The
  callers broadcast it as before. Every lobby event runs the fill (a member joining, msg 0; a team formed, msg 9; a
  requeue, msg 7; the battle's loser requeued); when the room's match changed with no event since (the host's matchup
  not the room's for 3 s, no team request running), the host requeues one player outside the match (C 0xADCB70, as the
  Ready countdown does), at most every 5 s. RE says it is safe: the matchup is a plain 16-byte value the host alone
  writes, every reader (the start check, the Ready countdown 0xAA8810, the Form Team check, the loser's requeue
  0xA9A790) takes whatever it holds, and the ready gate still decides the start. The 1v1 Ready (ROOM-BATTLE) is
  unchanged, so a room host without an id (an older member) falls back to it.
- **2v2.** The room's mode is 2v2 (`room::Rules::teams`, P1&P3 vs P2&P4). The host's matchup starts with the two points
  alone, so each point is a competitor with its side alone, which Form Team requires (C 0xAA8F30: the asker in the
  matchup alone on its side, the partner not in it, in the lobby, not busy, in no team). Each point calls the lobby
  menu's Form Team (its IListener vf10) with its partner; the partner's machine answers the request box (NOB_0209,
  Yes/No with a name, 0x809) Yes as its Yes button does (2V2-FIX: the window's answer +0x54 = 0, then its close C
  0x9DF830, calls::AnswerYes; not the pad's Confirm: the box's default is No, and every Confirm of the first runs
  refused the team), once it has been idle 500 ms and only when the asker is the room's point; a Yes that cannot be made
  leaves the box to the player. A point Confirms a refusal's OK box, says each refusal, and from the third says that the
  2v2 cannot start (it keeps asking every 5 s); a partner whose Yes brings no team in 10 s says so once. The team formed
  (msg 9: both records' partner and team number, one record moved beside the other by 0x4155D0) runs the fill, which now gives that side's partner.
  No fighter is Ready until the lobby's matchup is the room's two teams (`Pairing::ReadyAllowed`), so the lobby never
  starts the points alone. The battle plan (PL SlotMap) then has four machines with one slot each; `RoomBattle` fails a
  plan whose sides split the room's teams (`the game paired other teams`) and maps the winning game side back to the
  room's team (both members win; the game may put the room's side 2 on its side 0).
- **The room's start.** The host starts only once every member up on the bridge is in the room (I12 note): the first
  match of the e2e rooms of four had started before two members said hello ("match 1 starts (2 machines, 0 watching)").
- **Switch.** `SFXT_LOBBY_PAIRING=0` (I11) leaves the pairing to the game's queue.
- **Files.** `src/sfxt/LobbyPairing.*` (rules, `SfxtLobbyPairing`), `cmake/sfxt_29_lobby_pairing.cmake`,
  `LobbyCalls.*` (the queue fill detour, the reads, Form Team, the box's Confirm, the requeue), `OnlineBuild.*` (2V2
  columns, Community only), `OnlineLobby.cxx` (wiring, the `lobby player` line), `RoomLink.*` (`MatchLineup`, the start
  line's mode, SFXT_ROOM_MODE), `room/RoomBattle.*` (`LobbySeatsOf`, the team check), `ui/EmberOnline.*` (the start's
  wait, the host mode), `net/BotIdle.hxx` and two lines in `Sidecar.cxx` (SFXT_BOT_IDLE); e2e `matrix.json`
  (testpc-4-2v2, testpc-3-challenger, `envBySeat`), `E2e.psm1` (envBySeat), the two flows and their dry-run
  expectations; tests `tests/sidecar/lobby_pairing_test.cxx`, `tests/room/room_battle_test.cxx`,
  `tests/ui/ember_online_test.cxx`.
- **Not run:** the game (the test PC and the Deck come in the next step). Static only: every address in ADDRESSES.md
  "2V2". Unknown until the runs: ~~that NOB_0209's default button is Yes~~ (it is No: the runs of 2026-11-10, 2V2-FIX), that a team formed
  in the lobby (msg 9) is what the stage select's team info and the battle take as the team (Setting +0x18, the
  `SendTeamInfo` post), that the host's own requeue reaches its own handler (the countdown relies on it), the lobby's
  behaviour when a matched point's team request crosses the Ready countdown, and U12 (one of the four drops).
#### COMPAT: Ember's xlive.dll answers all 114 ordinals itself, no compat stub, no XLiveLessNess (release blocker, 2026-11-10)

Beta 1 shipped Ember's xlive.dll with 40 `.def` forwarders to `sfxt_xlive_compat.dll`, a third-party offline stub
(b332a5bd) that only the test install had. The launcher gave the game Ember's xlive.dll only when that stub was there, so
every player's PC ran the game's own xlive.dll (XLiveLessNess), with the line `xlive: sfxt_xlive_compat.dll is in neither
the game's folder nor the launcher's; the game's own xlive.dll`.
- **Ordinals.** The 40 F rows are I (Ordinals.inc, no F class any more; the cmake refuses one), declared in Api.hxx (the
  frozen file's change this entry records): protected buffers,
  protected data and profile settings in `ApiProfile.cxx` and `PBuffer.*`; the LIVE services and guide screens in
  `ApiOffline.cxx` (`Offline.hxx`); XCloseHandle/XEnumerate answer a foreign handle themselves (FALSE; no items and
  18). Each answer is the stub's, return value and writes, because every test run until then was made with them, except:
  the protected-data size questions answer HRESULT_FROM_WIN32(122) as XLLN does (the stub: S_OK and a bare 122),
  copies are bounded, XLiveUnprotectData gives back the whole blob (the stub cut it to 12 bytes), protected buffers are
  zeroed, XUserReadProfileSettings answers the ids asked (the stub: 2 KB of zeros), and 5376 refuses as 5372 and pops its
  six arguments (the stub answered 0 and popped none). Each is invisible to the game's callers, or (5376) fixes a stack
  break; XLIVE_API §10b has the table, every caller named.
- **Bring-up.** DllMain.cxx loads nothing (`LoadCompatRoutes`, `CompatRoutes`, `SetPBufferWriter` are gone; the DLC
  licence goes into Ember's own protected buffer). xlive.log: `xlive: ordinals: all 114 Ember's own (no compat stub, no
  XLiveLessNess)`, and one `(offline, first call)` line per offline ordinal.
- **Launcher.** `ChooseXlive` gives the game Ember's xlive.dll whenever it is beside the launcher (`xlive: Ember's,
  complete (all 114 ordinals; no compat stub, no XLiveLessNess)`); `SFXT_XLIVE=game` keeps the game's own.
- **Saves (SAVES.md §1a, §1b).** The save files are an envelope whose checksum goes through XLiveProtectData; the stub,
  XLLN and Ember all protect by copying, so every save loads under each. The folder is the offline XUID's,
  1000100010001000, as under the stub. A player whose save was made under XLiveLessNess (Beta 1: `e0000000xxxxxxxx`;
  a Community Fix without Ember: `00090000xxxxxxxx`) gets it copied once into that folder by the launcher (the newest
  one; the original kept; never over an existing save.dat; in the Documents the game uses, the instance's with
  `SFXT_DOCUMENTS=instance` too, so an e2e seed can carry an XLLN folder; not with `SFXT_SAVE_XUID=online`): `save: the save in savedata\<folder> copied to savedata\1000100010001000 ...`.
- **Harness.** `matrix.json` `machines.testpc.instances.files` no longer lists the stub, and `absent` removes it from
  an existing copy (never from the source).
- **Tests.** `SfxtXliveOffline` (each group), `SfxtXliveSaves` (the envelope on Ember's ordinals, call for call as
  C 0x5CBDE0/0x5CBEE0; the e2e seed save file for file when it is on the PC; the carry-over), `SfxtXliveCompatDiff`
  (DEV only, skips without the stub: Ember's built xlive.dll against the stub, the game's arguments, the verdict per
  ordinal), `SfxtXliveExports` (no forwarder; the 40 pop their arguments), `SfxtXliveDll` and `SfxtXliveRedirect`
  (a stray stub is never loaded), `SfxtXliveNotify`, `SfxtXliveContent`, the harness case for `absent`.
- **Not run:** the game (the coordinator's test PC runs: one boot to the main menu with no stub and no XLLN in the copy,
  with a fresh save and an existing one, then the 2P/4P room matrix). Unverified until then: that a save made under
  XLLN and carried over loads (the envelope is the same; nothing found binds a save to its folder's XUID, but the
  save's own contents were not read).
#### DROPIN: SFTK.exe started by itself starts Ember, in a portable folder (owner, 2026-11-10; guide `docs/guides/PORTABLE.md`)
- **Ask.** In a portable layout (`<root>\Street Fighter X Tekken\` the game, `<root>\SFxT Ember\` the release zip),
  starting `SFTK.exe` the usual way brings Ember up, as XLiveLessNess did: no launcher, no renamed exe. An option next
  to the launcher, not the default install. Ember replaces XLiveLessNess there completely (owner): no XLLN backup by
  default, and the "without Ember" fallback is Ember's plain xlive.dll (`Enabled=0`), not XLLN.
- **The start (`src/xlive/dll/DropIn.*`, `DropInCore.*`).** Ember's xlive.dll in the game folder with an `ember.ini`
  beside it (`EmberDir`, `Portable`, `Enabled`). Its `DllMain(PROCESS_ATTACH)` only looks (loader lock): `ember.ini`
  there, the exe imports xlive.dll (so this is the process's start; read from the image, not from `lpReserved`, whose value
  under Wine was not checked), no `SFXT_LAUNCHED` (I11, the launcher now sets it) and no sidecar loaded. It then writes a
  5-byte JMP over the exe's entry point and keeps the originals. **The code, not `AddressOfEntryPoint`:** Windows
  takes the first thread's start address from the image when the process is created (the kernel's section info), before
  any DLL loads, so an in-memory header change is never read; Wine has taken it from the header or from the image info
  depending on its version. The bytes at that address are what every loader runs. The stub (a naked thunk: `call`
  the C++ part, `jmp eax` to the original entry, so the entry point gets the loader's stack untouched) runs on the
  main thread after every `DllMain`, before any game code, the game's CRT start included. It puts the bytes back, reads
  `ember.ini` and `<EmberDir>\sfxt.env` (the launcher's rule), sets the launcher's environment (sfxt.env first; then,
  each only when unset, `SFXT_DATA_DIR=<EmberDir>\data` with `Portable=1`, `SFXT_FAST_BOOT=1`,
  `SteamAppId`/`SteamGameId=209120`; then `PATH` with the Ember folder first), each with `SetEnvironmentVariableW`
  and `_wputenv_s` (the CRT's copy: the sidecar's `getenv` shares xlive's ucrt, which read the environment before the
  stub), checks the sidecar's version and loads it with `LoadLibraryExW(<EmberDir>\SfxtSidecar.dll,
  LOAD_WITH_ALTERED_SEARCH_PATH)` (its GGPO, sentry, spdlog, fmt, zlib1 from its own folder). The sidecar's `DllMain`
  then runs before the exe's entry point, as its patches assume (FastBoot.cxx, Instance.cxx). Any failure (no Ember
  folder, no sidecar, another version, `Enabled=0`, an exception) leaves the game on Ember's plain xlive.dll with no
  message. The stub's lines are kept and written at the top of `xlive.log` by `XLiveInitializeEx`
  (`[<ms>] xlive: drop-in: <what>`; not an I10 line, no verdict reads them but testpc-dropin).
- **Version guard.** xlive.dll and SfxtSidecar.dll get a VERSIONINFO (`cmake/sfxt_31_dropin.cmake`, ProductName
  `SFxT Ember`, ProductVersion `SFXT_EMBER_VERSION` with a nightly's suffix); the stub loads only a sidecar whose
  ProductVersion is its own (`GetFileVersionInfo`, no code of the sidecar runs), and the installer checks the pair the
  same way. xlive.dll gains one import, VERSION.dll (a system DLL).
- **Install (`scripts/portable/Install-DropIn.ps1`, shipped in the zip with `PORTABLE.md`).** Windows PowerShell 5.1
  and 7. Every check before any change: the game exe's sha is a supported executable in `patch\manifest.json`; the
  Ember folder's xlive.dll is Ember's (version info, or an `EmberNet_Version` export) of the sidecar's version; it has
  **no forwarder to `sfxt_xlive_compat.dll`** (its export table read: while D23's 40 forwarders are there a portable
  folder, which has no compat stub, could not start the game, so it refuses until package COMPAT lands); and
  `SfxtPatch verify --game <game>` passes (the drop-in start has no launcher to line the data up per start; the refusal
  says how: `SfxtPatch build`, or one launcher start). Then, printed first and only with `-Force` (or `-Confirm`): an
  older stub install undone (a small `SFTK.exe` beside `SFTK.game.exe`, whose sha must be a known game exe: the stub
  and `SFTK.game.exe.cfg` deleted, `SFTK.game.exe` renamed back; `verify` runs after this step there); XLiveLessNess
  removed: its xlive.dll (by its version info, ProductName XLiveLessNess), `xlive.lib`/`xlive.pdb` (with XLLN symbols
  in them), `xlln*` files and `XLiveLessNess\` **except `XLiveLessNess\dlc`**, which Ember's xlive.dll serves the DLC
  licence packs from (`Content.cxx`; removing it locks the DLC characters); `-KeepXlln` renames XLLN's xlive.dll to
  `xlive.xlln.dll` and keeps the rest; an xlive.dll that is neither is kept as `xlive.pre-ember.dll`; Ember's xlive.dll
  copied (or updated), `ember.ini` written if missing (kept otherwise). Idempotent. `-Uninstall` removes `ember.ini`
  and Ember's xlive.dll and puts a kept `xlive.xlln.dll`/`xlive.pre-ember.dll` back; without one it says XLLN must be
  reinstalled from its own package.
- **Patch overlay.** Not built per start in drop-in mode: the sidecar serves `<EmberDir>\patch\overlay` (its default,
  the folder `SfxtPatch build` and the launcher write), so the data must be lined up once beforehand.
- **Files.** `src/xlive/dll/DropIn.{hxx,cxx}`, `DropInCore.{hxx,cxx}`, `DllMain.cxx` (Arm, the log flush),
  `src/sfxt/Launcher.cxx` (`SFXT_LAUNCHED`), `cmake/sfxt_31_dropin.cmake`, `scripts/portable/Install-DropIn.ps1`,
  `scripts/portable/Invoke-DropInBoot.ps1`, `scripts/package.ps1` (ships the installer and the guide),
  `docs/guides/PORTABLE.md`, README; tests `tests/xlive/dropin.cmake`, `dropin_test.cxx`, `dropin_start_test.cxx`,
  `probe/probe_dropin_game.cxx`, `probe/probe_sidecar.cxx`, `probe/probe_sidecar_dep.cxx`,
  `tests/portable/install_dropin_test.ps1`.
  B163 (hotfix): the launcher moves Ember's files left in a game folder away (`src/sfxt/LeftOvers.hxx`,
  `cmake/sfxt_34_left_overs.cmake`, which also builds `DropInCore.cxx` into the launcher to read a drop-in's
  `ember.ini`; tests `tests/launcher/left_overs.cmake`, `left_overs_test.cxx`).
- **Tests.** `SfxtXliveDropIn` (unit): ember.ini (BOM, comments, sections, quotes, casing, UTF-8, notes for what it
  does not understand), EmberDir resolution, sfxt.env, the environment plan and its precedence, the JMP bytes, the
  patch and its restore on a function of the test, the import check. `SfxtXliveDropInStart` (unit): the build's
  xlive.dll in a made-up layout started by `CreateProcess` alone; the stand-in game's own `/ENTRY` finds the stand-in
  sidecar loaded, its `getenv` saw the data dir, fast boot, sfxt.env and SteamAppId, its own import came from the
  Ember folder, and the entry point's bytes equal the file's again; the user's data dir and fast boot kept,
  `Portable=0`; and no sidecar (the game still on Ember's xlive) with `SFXT_LAUNCHED`, a sidecar of another version, a
  missing Ember folder, `Enabled=0`, no EmberDir, no ember.ini. `SfxtDropInInstall` (script): dry run, install,
  re-run, update, uninstall, `-KeepXlln` round trip under Windows PowerShell 5.1 (restores the folder byte for byte), a
  foreign xlive.dll, the stub undo, and refusals that change nothing (unknown `SFTK.game.exe`, unknown exe, mixed
  release, data not lined up, no Ember folder, the build's own xlive.dll while it has the compat forwarders).
- **e2e (not run here; the coordinator runs games).** `scripts/portable/Invoke-DropInBoot.ps1` (testpc-dropin): one
  game on the test PC, the zip and a junction copy of its game under `E:\GAMES\sfxt-bin\dropin` (the source only read),
  saves from the e2e seed (`SFXT_DOCUMENTS=instance`), `SfxtPatch build`, `Install-DropIn.ps1 -Force`, `SFTK.exe`
  from a scheduled task; pass on `drop-in: SfxtSidecar.dll ... loaded`, `sidecar: SFxT Ember ...` and `menu: the main
  menu takes input` within 180 s. Needs COMPAT merged (the installer refuses before).
- **Verified vs assumed.** Verified: everything in the tests above, on Windows 11 26200. Assumed (not run): Wine/Proton
  (that it loads the game folder's native xlive.dll, has `_wputenv_s` reach the sidecar's `getenv`, and supports
  `LOAD_WITH_ALTERED_SEARCH_PATH`; the entry patch itself does not depend on Wine's loader), the real game's boot to
  the main menu this way, and the Steam build (its SteamStub entry is patched the same way; not tried).
#### SFXT-SHELL: SFxT's own interface on the V2 kit, in place of SF4 Ember's shell (owner, 2026-11-15; design ROOM_CONNECT_UX.md §5)

'Like SF4 Ember' means the look, not the shell (PIVOT_SF4_STYLE, clarified 2026-11-15): the V2 kit in SFxT red
stays, and the screens become SFxT's own, designed around the game's built-in online mode. EMBER-UI's reuse of
`ApplicationShell` (hidden rows, `ember::SnapshotOf` mapping SFxT's one room onto SF4's multi-table snapshot,
`Ported` preferences) is superseded by this package; its **netcode contract is not** (the four obligations —
`roomlink::Pump` every frame, `TakeMatch`/`Report`, the curtain call, `SetPick` — and I6, I8, I12 are unchanged).
- **Kept from the submodule** (pin back to plain `sfxt-v2`; the local `sfxt-v2-ui` shell commit is retired with the
  shell): `v2::*`, `Theme.*`, panels, tags, hint bar, fonts, toasts, the on-screen keyboard, `MenuNavigation`,
  `ControllerNavigation`, `v2::SetPalette`, and the settings panels that are kit-level (name, delay, controller
  prompts, layouts, speech). `ember-settings.json` and SETTINGS' helpers unchanged.
- **New screens** (`src/sfxt/ui/shell/`), drawn from `room::State` + `native::Inputs` + the sidecar's flow facts,
  with no sf4e view-model translation: Online play (entry: Create, Join, Public rooms, Settings, facts pane),
  Create (only what the native mode takes: mode, rotation, rounds/timer into the Endless criteria, visibility),
  Join (code box, last room, live connect line, plain-words errors), Public rooms (cards, quick join), the Room
  board (member rows with a per-member **stage chip** — joining lobby / in lobby / in select / fighting / watching
  / result — fed by flow rows and `lobby here`; the line or the 2v2 team slots with Form Team progress; the current
  match strip; Ready as the one primary action; host's table options; blockers as designed banners: no save,
  expiry, fingerprint, bridge gone), and the handoff as a board state (stage chips move while HOOKS/FLOW walks;
  Ember's UI closes when this player's match starts). ROOM_CONNECT_UX.md §5.3 is the screen list of record.
- **Migration.** Lab first (`SfxtUiLab` keeps its state names, `--shot`/`--walk`, so the interfaces compare shot
  for shot); `SFXT_SHELL=sfxt|sf4` (I11 addition, default `sf4` until parity, then `sfxt`; remove with the glue)
  swaps `RoomOverlay::DrawNative`; then delete `EmberOnline`'s mapping layer (`SnapshotOf`, `PresenceOf`,
  `TableRules`, `Ported`, `HiddenRows`) and keep `Online`'s room/lifecycle logic under the new views.
- **Files.** `src/sfxt/ui/shell/*` (views and a `BoardView` model), `src/sfxt/ui/EmberOnline.*` (trimmed),
  `RoomOverlay.cxx` (the switch), `RoomLink.*` (FrameSfxt: the UI side's one entry the switch draws through; no
  netcode-side change), `lab/SfxtUiLab.cxx` (same states, both shells during bring-up),
  `cmake/sfxt_32_shell.cmake`, `NativeRoom.*` (`native::NetFault`, `Inputs::netFault`: NetStatus's failures by name,
  so the screens never match its prose) with `Sidecar.cxx` saying those failures in `NetFaultWords` (same words, no
  other change); tests `tests/ui/sfxt_shell_test.cxx` (`SfxtShell`, unit: every screen's view from
  made-up rooms, the stage chips from fed lines, blockers), `tests/ui/ui_lab_test.ps1` (both shells' shots).
- **Not run:** the game until the swap; the lab and unit tests carry the bring-up.
#### SKIP-LOBBY-UI: skip the built-in lobby's UI, keep its functionality (owner, 2026-11-16; design SKIP_LOBBY.md)

After the beta's field data. Skip the Endless lobby's **UI** (plate screen, queue, the player-pressed Ready, the
on-screen countdown) so the room's paired machines go straight to the game's character select; **keep the lobby's
functionality** — the shared XSession, the matchup (C 0xBAD270), readiness, the start (`XSessionStart`), and the
`Battle::Setting` records in matchup order (C 0xAA5240). Not a replacement of the lobby (that is the forced-Versus
path that desynced, SFXT_ONLINE.md "Why"): this finishes what the curtain already does. Today HOOKS/2V2/ROOM-BATTLE
already force the lobby's matchup, press its Ready (session vf26) and let its countdown start the battle, all under
Ember's board.
- **The one new piece.** Fire the lobby's own start — the `XSessionStart` + `EB_Lobby → CharaSelect` transit the
  countdown (C 0xBAD380) performs — from code (the HOOKS way, a direct call to the countdown's start unit), the
  instant the room's matchup is set and every matched machine is present and room-ready, with **no on-screen
  countdown waited on or shown**. Run the whole start, not just the transit: forcing the transit without the
  `XSessionStart`/StartLoad (C 0x7B25F0) would let select read an unstarted session and desync.
- **Depends on.** SFXT-SHELL (the room board replaces the lobby screen entirely in the common path; the "joining
  lobby / in lobby" stage chips collapse to room → character select), HOOKS and 2V2 (the matchup/Ready drive this
  package reuses). ROLLBACK-ONLY unchanged. No I2/I3 wire, room-model, or GGPO change.
- **Unknown until the runs (the §5 experiment, two PCs).** That the countdown's start is a callable unit the host
  can invoke early with the matchup set, and that it leaves the `Battle::Setting` records (0xAA5240) byte-identical
  to a normal countdown start on every machine; that select/stage/battle play to result with no DESYNC. Fail → the
  countdown does more setup than start+transit; replicate that too (still the lobby's own calls). RE map to come in
  `D:\sfxt-re\docs\LOBBY_HOOKS.md` ("SKIP-LOBBY-UI").
- **Next (separate package).** Multiple simultaneous matches in a room (disjoint machine sets, each machine in one
  battle System): the RE of whether the one lobby session holds two matchups or each concurrent pair needs its own
  Endless session (SKIP_LOBBY.md §4). Settled after this package lands.
- **Files (planned).** `src/sfxt/LobbyCalls.*` (the early start call), `src/sfxt/LobbyHooks.*` / `OnlineLobby.cxx`
  (fire it when the room's match is ready, in place of waiting on the plate countdown), `src/sfxt/room/RoomBattle.*`
  (the "matched and room-ready → start now" gate), `OnlineBuild.*` (Community addresses), a `SFXT_SKIP_LOBBY_UI`
  switch (I11 addition, default off until the two-PC proof); tests `tests/sidecar/*` (the gate), e2e flows (the
  room reaches select without a lobby countdown). RE addresses in ADDRESSES.md "SKIP-LOBBY-UI".
- **Not run:** the game (two-PC desync proof is the acceptance test; lab/unit carry bring-up). It does not block or
  change the beta.

### After the stable alpha (todos)
- **WIKI**: the install/play guide and wiki (Windows, Steam Deck, the patch/version lining up, rooms,
  troubleshooting), generated from `docs/guides/` and published automatically (CI to the GitHub wiki of
  FRaccie/SFXT-Ember or Pages) on each release.
  The guide must include the **first start**: on a fresh profile the game creates a save and shows
  notices that must be confirmed (OK) before menus work; until that is done, starting a game ends in
  "Failed to load game. The game cannot continue. Returning to the Title Screen." List each screen of
  that first start, with shots, for Windows and the Deck.
- **FIRST-START (e2e and launcher, before the alpha)**: the e2e harness (E2H/M1) must get every test
  instance past the first start: drive the save creation and the notices with `SFXT_PRESS`, or seed
  each instance from a save made once that way (RX3's recipe), never from a player's real save. The
  launcher/room screen should detect "no save yet" and tell the player to finish the first start
  before going online. (UNLOCK did the harness part, the seed, and FLOW answering the first start; SETTINGS the room
  screen's "no save yet"; the launcher has none; the guide's list is `docs/guides/FIRST_START.md`, its shots are
  still to come.)
- **SHOTS**: automated screenshots for the guides (the UI lab `SfxtUiLab --shot` for Ember screens, the
  game driven by `SFXT_PRESS` + `game-drive.ps1 shot` for in-game steps), reusing SF4 Ember's guide-shot
  pipeline (`src-guide-shots`, `ui_render_test`), regenerated in CI so the guide never goes stale.

### Wave 6 (after M3; not needed for the phase 2-3 goal, but listed so nothing is lost)

| Id | Package | Deps | Game |
|---|---|---|---|
| T3 | Two PCs and the Steam Deck: `scripts/e2e/{Invoke-TestPc.ps1, testpc-agent.ps1}` (TEST_PLAN §7) to `fraccie@192.168.0.189` and `deck@192.168.0.112` (Proton; address updated 2026-11-15). LAN, then `--relay-only`, then impaired. Replaces `lab/sfxt-testpc.sh` | M3 | yes |
| INV | Invite join: queue `XN_LIVE_INVITE_ACCEPTED` + answer 5315 with the host's XSESSION_INFO (XLIVE_API §9, ONLINE_FLOW §6); a UI "Join" that skips the menus | M1 | yes |
| R5 | Retire the forced Versus: Match.cxx forcing hooks, Room.cxx, the `!pair` legacy path in the bridge, SpawnBridge legacy args | M3 | yes (regression) |
| UI2 | HUD in red, toasts, settings (EMBER_PORT C; the third Ember commit decision) | UI1 | no |

---

## 4. Remaining unknowns and the experiment that settles each

| # | Unknown | Blocks | Experiment (package) |
|---|---|---|---|
| U1 | Guest call order, the SearchEx procedure index and filters, the join-form Create flags | XC1 search filter, M1 | XLLN guest trace (RX1); then compare with Ember's own `xlive.log` in M1 |
| U2 | The `u16 settings[8]` and criteria layout; the lobby Size range | direct menu hooks (not used in M1-M3), flows | RX1 logs `XUserSetContext` per option |
| U3 | Menu cursor paths, the Search/Create tab key, back mask, default rows | M1 flows | RX1 with `SFXT_PAD_LOG=1` plus shots; recorded in the flows |
| U4 | Computer-rank encoding and pre-seed; the benchmark prompt on fresh profiles | M1 (instances ≥1) | RX2 (writer and save offset) + RX3 (a hand-verified recipe) |
| U5 | Save root and two instances on one save | M1-M3 | RX3 (Procmon); e2e instances use `SFXT_SAVE_XUID=online` until shown safe |
| U6 | The player vector in 3-member and pair sessions (the trace showed slots 01/02) | SC2 plan correctness | SC3's `e2e: director slots` line in M1/M2. The I8 plan does not depend on the slot numbering |
| U7 | Scramble 4-human 2v2; what Form Team (kind 8) is | `four-rollback` shape | **Static (2V2, 2026-11-10):** Form Team is the lobby model's team request (ch05 msg 8, 0xAA8F30 -> 0xADD510), answered by the asked machine (msg 9, 0xAA9EC0 -> 0xADD480), formed on every machine by 0xADDAC0 (both records' partner and team number); 2v2 is the Endless lobby's team battle, not Scramble. To be confirmed by testpc-4-2v2 |
| U8 | The Endless queue rule (who fights next) | e2e expectations only | **Static (2V2):** C 0xBAD270, the first two units in queue order; the battle's loser to the back (0xA9A790), a not-Ready matched side after 1500 frames (0xAA8810). The room's host now puts the room's pair there |
| U9 | Rejoin of a dropped member within 45 s (stale RemotePeer) | M2 `drop` | RX1 and M2 (the new gen per I1 is the design answer) |
| U10 | Does the native flow tolerate a battle with no VDP input records (KeepAlive 45 s, the 6/21 s battle sync check `sub_7C0C80`, Wait→Main in the same update) | M3 | M3 two-rollback 0 ms row with a 3-minute match; xlive `traffic` lines show keepalives; on failure, fall back to letting kind-1 records flow (do not zero the D+0x54 send path) and note it |
| U11 | `XHVCreateEngine` failing for a whole session; `XShowMessageBoxUI` online | M1 | M1 (look for dialogs/hangs); if needed, an S stub engine |
| U12 | 2v2 policy when one of 4 drops | SC2 | Decision for now: end the battle for all (as 1v1). Revisit after M3 |
| U13 | (Closed by ROLLBACK-ONLY: no native-netcode battle any more.) Do the native-netcode checksums at (round key, frame) agree across peers | M1/M2 desync oracle | M1: compare the `net: native` lines; if they differ, the M1/M2 gate is completion and winner only. M1 run 2: they differed after the first KO (fighters' Command::Component kept uncorrected predictions); pkg/SUMS leaves it out, to be confirmed on two PCs. The native sum then checks no state in Command::Component (about 1 KB per fighter, including any charge or motion counters there), so a divergence that stays inside it shows only once it reaches other hashed fighter state; the GGPO `sum` lines still hash it |
| U14 | The compat stub's origin and licence (is it redistributable for users without it) | packaging for others (not the tests) | **Closed by COMPAT (2026-11-10):** not needed; Ember's xlive.dll implements the offline ordinals itself (D23, XLIVE_API §10b), with save-format tests (SAVES.md §1a) and a DEV-only differential test against the stub (`SfxtXliveCompatDiff`) |
| U15 | 4 instances at 60 fps on one PC; `PrintWindow` on D3D9 | M2/M3 | M2: the slowest-frame warning and a shot check; else 4-member bounds are judged on T3 |
| U16 | Iroh relayed `max_datagram_size`; `--local` builder API on iroh 1.1 | BR2 | **Settled by BR2.** Relayed: 1162 B (Iroh's relays, 2026-11-08). Direct on loopback: 1162-1414 B. The game's datagrams of up to 1208 B can be above it, so they go on a uni stream (logged once per connection). `--local` works on iroh 1.1 (`presets::Minimal`, `RelayMode::Disabled`, `clear_ip_transports`, `bind_addr("127.0.0.1:0")`); no `--link udp` transport was needed |
| U17 | `XSessionStart` wait on `ctl+0x90` in non-ranked play | M1 | M1: if no `XSessionStart` appears after StartLoad, trace `0x7B1B50` |
| U18 | Long PENDING from `XNetGetTitleXnAddr` (a seat arriving late) | M1 | M1: start the hub after the game; D15 makes this rare in practice |
| U19 | The replay recorder cursor (+0x6C) and rollbacks (duplicate frames in saved replays) | after M3 | **Settled by REPLAY (2026-11-09):** it duplicated frames; the recorder (ReplayIO slots, the recorded codec) and the Replay director's counters are now saved with each GGPO frame (BATTLE_INPUT Q5). Still to do: save a replay after an impaired M3 match and play it back in the game |
| U20 | Does the Community build need Steam running from the launcher | M1/T3 | M1 preflight records it |
| U21 | Host migration over a star whose hub is leaving | out of scope | Decision: the room ends with the host (`host-quit` checks a clean return) |

---

## 5. Ownership rules (parallel worktrees)

- `CMakeLists.txt`: S0 only. Every other package adds `cmake/sfxt_<NN>_<name>.cmake` (NN orders them) and
  `tests/<area>/<name>.cmake`.
- `src/sfxt/Sidecar.cxx`, `Match.cxx`, `Sfxt.hxx`: a serial chain **SC1 → SC3 → SC2**. No other package touches
  them; fixes in M1/M2/M3 land after that chain.
- `src/sfxt/System.cxx` (the positional Build table): untouched. New addresses go in `OnlineBuild.cxx` (SC1
  creates it, SC2 only reads it, and RX2's corrections are applied by whichever SC package is open).
- `src/sfxt/ui/*`, `RoomOverlay.cxx`, `lab/*`: EP, then UI1.
- `src/xlive/core/*`: S0 files are frozen. XC1, XC2 and XT each own disjoint new files. `Api.hxx` changes need a
  plan update.
- `rust/sfxt-bridge/*`: BR1, then BR2. IMP owns only `src/impair.rs`, and BR2 adds `mod impair;`.
- `scripts/e2e/*`: E2H owns the harness; M1/M2/M3 add flows only (and harness fixes after E2H has merged).
- Launcher, package.ps1 and the installer: XD only.
- Merge order inside a wave is free. After each merge, the next merger runs `scripts/test.ps1 -Label unit` and
  `build.ps1` again.

---

## Open questions

1. Who approves the push of `sfxt-v2` to the Ember fork (EP), and whether that tip can wait for the
   `otherOpponent` fix on `arcade-full-room`.
2. (Settled, owner 2026-11-09, PIVOT_SF4_STYLE.md: rollback is always on, no `SFXT_ONLINE_ROLLBACK` switch, no
   fallback to the native netcode; ROLLBACK-ONLY.)
3. (Settled, COMPAT 2026-11-10: Ember's xlive implements the offline ordinals itself; nothing of the stub ships, U14.)
4. D9: six members are allowed, but tests stop at four. Is a 5- or 6-member lobby acceptable untested?
5. D20: the Auto delay cap (4) holds frames above about 200 ms one way (TEST_PLAN §1.4). Raising it is a product
   decision for after the M3 matrix.
6. U12: what 2v2 should do when one of the four drops (abort for all, or idle input for that slot).
7. EMBER_PORT open questions 2-5 (palette reach, brand mark, localisation, Rules row) stay for UI2. EP takes the
   minimal choices listed above.
