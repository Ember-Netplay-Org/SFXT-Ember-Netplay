# SFxT native online: the game's transport over XSockets, and how Ember carries it

Status: spec (2026-11-08). Scope: everything under `NetSys` that touches a socket: `Comsys::{CommSystem_XLive,
Peer_XLive, LocalPeer_XLive, RemotePeer_XLive, Socket, SocketPolicy{VDP,TCP,UDP}, SendBuffer(VDP),
RecvBuffer(VDP), Channel}`, the QoS ping threads, and the guest's search/QoS/join calls. The second half is
the design of Ember's socket layer (xlive.dll + sfxt-bridge).

Evidence: Hex-Rays on the Steam build with RTTI names (`steam.i64`, unpacked 662b50cd), cross-checked against
`TRACE_SPEC.md` (host-side XLLN trace). Community Fix v1.1 (fc1d9604) addresses were ported with the masked
byte-window method (`D:\sfxt-re\tools\port_addresses.py`, 48-byte window, unique hit) because `fix11.i64` was
not analysed yet. **Steam addresses unless marked C.** The decompiler's `vfN_oK` names are vftable-slot labels
of the RTTI script; a few of them (`CommSystem::vf4_o8`, `vf5_o8`, `vf9_o8`, `vf10_o8`, `vf13_o8`) are really
the per-state handlers of the peer state machine, named here by what they do.

## 1. Object model

```
CommSystem_XLive  (singleton object at 0x11D19B0; ctor 0x7C4460; vftable 0xE4651C)
 ├─ PeerHolder (this+0x30): vector<Peer_XLive*> at this[15..16], 8 peers = 1 LocalPeer + 7 RemotePeer (Init vf8 0x7C46C0)
 ├─ Channels: 8 x Channel (CommSystem::vf8 0x7C6E50), ids 0..7 = the TLV "channel" byte
 └─ QoS ping object at 0x1331D08 (ctor 0x7C4D30): own VDP Socket (port 1002) + 2 threads
```

`dword_11D19B0` vftable slots used by NetSys (byte offset → function):
`+0x04` vf1 0x7C4060 connect by XNADDR · `+0x10` vf4 0x7C41A0 peer by 64-bit id · `+0x30` vf12 0x7C4180 packet
sender by id · `+0x44` vf17 0x7C4270 adopt an accepted TCP socket · `+0x48` vf18 0x530240 peer holder ·
`+0x34` vf13 0x7C4130 local peer · `+0x28` vf10 0x7C4030 tick every peer (state handler, peer `+0x38`) ·
`+0x2C` vf11 0x7C4000 flush every peer (peer `+0x44` = `Peer_XLive::vf17` 0x7C5680).

### 1.1 Peer_XLive layout (same in Local and Remote; ctor body 0x7C5C60, Remote ctor 0x7C6170, Local 0x7C6370)

| Off | Field |
|---|---|
| +0x00 / +0x04 | vftable / `IPacketSender` vftable |
| +0x08 | `Socket*` VDP :1000 (local: owns it; remote: a copy of the local handle) |
| +0x0C | `Socket*` TCP (local: the :1000 listener; remote: this peer's connection) |
| +0x10 | `Socket*` UDP :1001 broadcast (handle copied like VDP) |
| +0x24 | `SendBufferVDP*` 1200 B (ctor 0xAFD740) |
| +0x28 | `SendBuffer*` TCP 4000 B |
| +0x2C | `SendBuffer*` UDP 1200 B |
| +0x30 | `RecvBuffer` 4000 B (TCP stream on remote; UDP :1001 on local) |
| +0x1000 | `RecvBufferVDP` 4000 B (VDP :1000, local peer only drains it) |
| +0x1FD8 | **peer id**, u64 = `{IN_ADDR, 0}` (local peer returns a constant self id, 0xF8ABD8) |
| +0x1FE0 | state: 0 idle, 1 connecting/opened, 2 connected, 3 closing, 4 dead |
| +0x1FE4 | flags: bit0 VDP path up, bit1 TCP up, bit2 local |
| +0x1FE8 | bit0 VDP flush pending, bit1 TCP flush pending, bit2 **initiator** (we open the TCP) |
| +0x1FEC | listener (dispatch target) |
| +0x1FF0 | IN_ADDR + dotted string[16] at +0x1FF4 |
| +0x2004 | XNADDR, 36 B (compared bytewise to find a peer) |
| +0x2028 | ping ms (from the QoS table) |
| +0x2030 | `timeGetTime()` of the last state change (connect timeout) |
| +0x2034 | index in the QoS ping table (-1 none) |

### 1.2 Socket and policies

`Socket` = `{vft, SOCKET handle (-1), ISocketPolicy*, owned}`; vftable 0xE46174. `vf14` (0x52F870) = valid.

| Slot | Steam | C | Call | Notes |
|---|---|---|---|---|
| vf1 create | 0x7C7460 | | policy vf0 | |
| vf2 close | 0x7C7920 | | XSocketClose (4) | only if owned |
| vf4 sendto | 0x7C7850 | 0x7C7010 | XSocketSendTo (24) | WSAEWOULDBLOCK → 0, other error → -1 |
| vf5 send | 0x7C78E0 | 0x7C70A0 | XSocketSend (22) | same |
| vf6 recvfrom | 0x7C7780 | 0x7C6F40 | XSocketRecvFrom (20) | WOULDBLOCK → 0 bytes, ok |
| vf8 recv | 0x7C77F0 | 0x7C6FB0 | XSocketRecv (18) | WOULDBLOCK → ok; **0 bytes → closed** |
| vf9 bind | 0x7C79B0 | 0x7C7170 | XSocketBind (11) | INADDR_ANY:port, **result ignored** |
| vf10 connect | 0x7C7720 | 0x7C6EE0 | XSocketConnect (12) | returns XWSAGetLastError on -1 |
| vf11 listen | 0x7C7710 | 0x7C6ED0 | XSocketListen (13) | backlog 16 |
| vf12 accept | 0x7C76C0 | 0x7C6E80 | XSocketAccept (14) | |
| vf13 blocking | 0x7C7690 | 0x7C6E50 | XSocketIOCTLSocket (6) FIONBIO = !arg | |
| vf15 writable | 0x7C75C0 | 0x7C6D80 | XSocketSelect(0, 0, &w, 0, {0,0}) + XWSAFDIsSet (34) | poll |
| vf16 readable | 0x7C74F0 | 0x7C6CB0 | XSocketSelect(0, &r, 0, 0, {0,0}) + XWSAFDIsSet | poll |

Policies (`vf0` create, `vf2` nonblock, `vf3` make sockaddr_in `{AF_INET, htons(port), in_addr}`):

| Policy | Create (Steam / C) | XSocketCreate | Options |
|---|---|---|---|
| VDP | 0xAFD640 / 0xAF8F70 | `(2, SOCK_DGRAM 2, 254 = IPPROTO_VDP)` | FIONBIO 1 (0x8004667E) |
| TCP | 0xAFD7F0 / 0xAF9120 | `(2, SOCK_STREAM 1, 6)` | FIONBIO 1, `XSocketSetSockOpt(s, IPPROTO_TCP 6, TCP_NODELAY 1, &1, 4)` |
| UDP | 0xAFD880 / 0xAF91B0 | `(2, SOCK_DGRAM 2, 17)` | FIONBIO 1, `XSocketSetSockOpt(s, SOL_SOCKET 0xFFFF, SO_BROADCAST 0x20, &1, 4)` |

```c
// SocketPolicyVDP::vf0 0xAFD640
result = xlive_3(2, 2, 254);              // XSocketCreate(AF_INET, SOCK_DGRAM, IPPROTO_VDP)
if (result != -1) { v2 = 1; xlive_6(result, 0x8004667E, &v2); }   // FIONBIO
```

### 1.3 Sockets, ports, threads

| Socket | Owner | Port | Mode | Thread |
|---|---|---|---|---|
| VDP | LocalPeer `+0x08` | **1000** | nonblocking | main (drained by the local peer's tick) |
| TCP listener | LocalPeer `+0x0C` | **1000**, listen(16) | nonblocking | main |
| UDP | LocalPeer `+0x10` | **1001**, SO_BROADCAST | nonblocking | main |
| TCP connection | each RemotePeer `+0x0C` | binds **1000** too (result ignored), connects to `peer:1000` | nonblocking (accepted sockets inherit it from the listener) | main |
| VDP QoS ping | 0x1331D0C | **1002** | **blocking** (`Socket::vf13(1)` → FIONBIO 0) | "QoS Recv" thread blocks in recvfrom; "QoS Send" thread sends |

Opening order (`LocalPeer_XLive::vf13` 0x7C58B0 / C 0x7C5070):
`VDP create → bind(1000)`, `TCP create → bind(1000) → listen(16)`, `UDP create → bind(1001)`; then state 1.
Before that, `QosPing::Start` 0x7C5490 (C 0x7C4C50) creates the :1002 socket and starts both threads. This
matches the trace order (1002, 1000 VDP, 1000 TCP, 1001).

## 2. Framing

### 2.1 Message (TLV)

Every game message on every transport is `[u8 channel][u16 BE length][payload]`
(`SendBuffer::vf2` 0xAFDA30 / C 0xAF9360 writes it with `XSocketHTONS`; `RecvBuffer::vf2/vf3` 0xAFDC90/0xAFDC30
read it with `XSocketNTOHS`). Channel 0..7 (`Peer::Send` rejects > 8). Several TLVs per packet/segment.

The NetSys message object handed to `Channel::Send` (vf0 0xAFE510 / C 0xAF9E40) and `Peer::Send`
(0x7C5940 / C 0x7C5100):

| Off | Field |
|---|---|
| +0x00 | u64 destination id: `{IN_ADDR, 0}` a peer; `{-1,-1}` self (looped back into the local Channel, never a socket); `{0,-1}` broadcast |
| +0x08 | u32 transport: **0 = TCP stream, 1 = VDP datagram** |
| +0x0C | u32 frozen flag (guess: no more appends) |
| +0x10 | write cursor |
| +0x14 | size |
| +0x18 | data, up to 2000 B |

`Peer::Send` appends the TLV to the matching send buffer, flushing first if it would not fit, and sets the
pending bit; `Peer::vf17` (0x7C5680) flushes every pending buffer once per tick (`CommSystem_XLive::vf11`):
VDP with `sendto(peer IN_ADDR:1000)`, TCP with `send`. Broadcast (`{0,-1}`) goes through the local peer's UDP
buffer to **255.255.255.255:1001**.

**Send results are not retried**: `SendBuffer::vf3` (0xAFD910 / C 0xAF9240) calls send/sendto once and then
resets the buffer whatever the result. A WOULDBLOCK or a partial TCP send loses data.

```c
v8 = a4 ? sock->sendto(v7, buf, port, addr) : sock->send(v7, buf);
this->reset();                    // vf4, always
return v8 >= 0;
```

### 2.2 VDP datagram

```
[u16 LE game-data length L][L bytes: TLV TLV ...][voice bytes, rest of the datagram]
```

`SendBufferVDP` (ctor 0xAFD740) reserves 2 bytes, each TLV adds `size+3` to that u16 (native order, so little
endian on PC: `3c 00` in the trace). Voice is appended raw after the game data (`Peer::vf1_o4` 0x7C5710 →
`SendBufferVDP::vf1`, which sets a flag that refuses more game TLVs). On receive, `RecvBufferVDP::vf0`
(0x7C4A50 / C 0x7C4210) skips the u16 and bounds the TLV parse by it; `CommSystem_XLive::vf6_o4`
(0x7C4830 / C 0x7C3FF0) hands the bytes after it to the voice processor (`sub_AFB030()+0x1570`). The trace shows
no voice bytes. Max datagram: 1200 B including the header.

### 2.3 TCP stream

TLVs back to back. `RecvBuffer::vf0` (0xAFDD30 / C 0xAF9660) reads up to the free space of 4000 B,
`vf6` (0xAFDE70 / C 0xAF97A0) compacts a partial TLV to the front. Close rules (`RecvBuffer::vf0` +
`Socket::vf8`): recv WOULDBLOCK = nothing yet; **recv 0 = peer closed → the game closes the socket**; recv -1 with
any other error → close. So a recv on a connect still in progress must say WOULDBLOCK, never ENOTCONN.

### 2.4 Dispatch

Local peer tick (`state 1`, 0x7C6720 / C 0x7C5EE0): accept loop (each accepted socket →
`CommSystem_XLive::vf17`, closed if no free peer), then drain VDP :1000 (`recvfrom` until 0 bytes), then UDP
:1001. Remote peer tick (`state 2`, 0x7C5E50 / C 0x7C5610): refresh ping from the QoS table, drain its TCP
socket; an invalid socket → disconnect. Each complete TLV goes to `CommSystem::vf6_o4` (0x7C6D10 / C 0x7C64D0),
which pushes `{source id u64, size u32, data}` into `Channel[ch]` (2000-B ring, `sub_AFE050` / C 0xAF9980).

**Source id of a received message**: VDP/UDP → `{recvfrom sin_addr, 0}` (no lookup, the raw from-address);
TCP → the peer's id `{IN_ADDR, 0}`. NetSys maps that id to a player (`sub_7B3760`).

## 3. Peer identity and connection

### 3.1 Connect (initiator)

`CommSystem_XLive::vf1` (0x7C4060 / C 0x7C3820) takes a 0x44-byte connect record:

| Off | Field |
|---|---|
| +0x00 | XNADDR (36 B) |
| +0x24 | XNKID (8 B) of the session |
| +0x2C | IN_ADDR (0) + string "0.0.0.0" |
| +0x40 | u32 initiator: 1 = we open the TCP connection |

It returns the existing peer whose stored XNADDR is **byte-equal** (36-byte compare, `sub_530340`), else
takes a free RemotePeer and calls `RemotePeer::vf13` (0x7C6560 / C 0x7C5D20):

```c
if (xlive_57(xnaddr, xnaddr + 36, &ina)) return 0;     // XNetXnAddrToInAddr(pxna, pxnkid, &ina)
if (xlive_65(ina)) { xlive_63(ina); return 0; }        // XNetConnect, on failure XNetUnregisterInAddr
memcpy(this + 0x2004, xnaddr, 36);  this[IN_ADDR] = ina;
state = 1; flags |= 1; t0 = timeGetTime(); initiator = rec[0x40];
```

Connecting state (0x7C6870 / C 0x7C6030): each tick `XNetGetConnectStatus(ina)`; on `2` (CONNECTED) it
registers the peer in the QoS ping table and, if initiator, runs `RemotePeer::vf3` (0x7C5830 / C 0x7C4FF0):
`create TCP → bind(1000) → connect(ina:1000)` and **state 2 at once** (no wait for completion; the first send
follows). Timeout: `timeGetTime() - t0 > 30000` → disconnect.

### 3.2 Accept

`CommSystem_XLive::vf17` (0x7C4270 / C 0x7C3A30): `XSocketGetPeerName` → IN_ADDR; a peer with that IN_ADDR
(still connecting) adopts the socket (`RemotePeer::vf10`), else a free peer runs `RemotePeer::vf12` (0x7C6A40
/ C 0x7C6200): `GetPeerName` again, state 2, `XNetInAddrToXnAddr(ina, &xnaddr, NULL)` → stored as the peer's
XNADDR. Trace order on the host: Accept, GetPeerName ×2, XNetInAddrToXnAddr, Select(write), recv JoinRequest.

### 3.3 Local address

Local peer state 0 (0x7C5AB0 / C 0x7C5270): `XNetGetTitleXnAddr(&xna)` until it returns nonzero
(0 = XNET_GET_XNADDR_PENDING is retried next tick); stores the XNADDR and `xna.ina` as its IN_ADDR. It is read
once per CommSystem life (CommSystem init on entering online, shutdown vf9 0x7C45A0 on leaving). It is also
read again for JoinRequest/partner data (`sub_7B9B10`).

### 3.4 Consistency rules this imposes

1. `XNetXnAddrToInAddr(X)` must return the IN_ADDR that `recvfrom` reports for VDP from that member and that
   `GetPeerName` reports on its TCP connections (peer lookup is by IN_ADDR on accept, by XNADDR on connect).
2. `XNetInAddrToXnAddr(ina)` must return **exactly** the 36 bytes that member's own `XNetGetTitleXnAddr` returns
   (it is compared bytewise with the XNADDR carried in JoinRequest / member lists / XSESSION_INFO).
3. IN_ADDR values are per receiver in XNet, but nothing forbids one global value per member. The only IN_ADDR in
   a payload is the QoS ping's (§4), which only its sender interprets. XNADDRs are in payloads (JoinRequest,
   JoinReply member list, XSESSION_INFO.hostAddress) and must mean the same member on every peer.
4. IN_ADDR must not be 0 (peer lookup treats id 0 as none) or 0xFFFFFFFF (broadcast).

### 3.5 Full mesh, not host relay (answered)

The **guest connects to every member**. `sub_7B5250` (C 0x7B49E0, the JoinReply handler) walks the reply's member
list (count at +0x20, 152-byte entries from +0x28 starting with the XNADDR): itself → self id; any other member
→ `CommSystem_XLive::vf1` with that XNADDR, the session XNKID, **initiator = 1**. Existing members accept (§3.2).
So every pair of members has its own TCP connection (the later joiner dials), and VDP goes `sendto` straight to
each peer. `Session::vf39` (0x7C0B30 / C 0x7C02D0) sends one copy per target id from
`Session_XLive::vf56` (0x7B2CD0 / C 0x7B2460; selector 0 = host, 4 = all players' peers, 5 = self + host,
1/3/6/7 member filters, meaning unverified). The trace's "host echoes every guest message to everyone" is the
**application's** ordering rule over this mesh (guests send lobby state to the host, the host rebroadcasts),
not a transport relay. Battle VDP is per pair (trace: two remote players each stream to the spectating host).

`sub_7B3910` (C 0x7B30A0, host side of JoinRequest) also calls vf1 with initiator = 0 for a joining
console's second user: the host never dials, it waits for the accept.

## 4. QoS ping on VDP :1002 (the game's own RTT)

Table of 8 entries × 76 B (`sub_7C4F90`), one per remote peer (`QosPing::Register` 0x7C5370 / C 0x7C4B30,
key = peer IN_ADDR at +0x24). "QoS Send" thread (0x7C4B40 / C 0x7C4300): every 500 ms, for each active entry
whose interval (+0x40) has passed, `sendto(entry IN_ADDR:1002)`:

```
0c 00 | u32 type 0 | u32 GetTickCount | u32 target IN_ADDR (as the sender knows it)
```

"QoS Recv" thread (0x7C5140 / C 0x7C4900, 32-byte window): blocking `recvfrom(32)`; type 0 → set type 1 and
send the 14 bytes back to the from-address; type 1 → `rtt = now - time`, find the entry by the payload IN_ADDR,
average of the last 5 → peer ping (+0x2028). The payload IN_ADDR is only read by its own sender, so it needs no
cross-peer consistency.

## 5. Timeouts and keepalive

| What | Value | Where |
|---|---|---|
| XNetConnect → CONNECTED | 30 s, then disconnect | 0x7C6870 |
| NetSys KeepAlive message per player | every 3 s (24-B `KeepAlive`, dest = the player's peer) | `PlayerEntity::vf3` 0x5366F0 / C 0x536780 |
| No traffic from a player | 45 s (0xAFC8), counter then drop | `sub_536BD0` / C 0x536C60 |
| Session operations (join, start proc) | 36 s (0x8CA0) | `sub_7B1020`, `sub_7B3320` |
| Session search + QoS | 12 s (0x2EE0) | `sub_7BE3A0` |
| Battle sync check | warn after 6 s, give up after 21 s | `sub_7C0C80` |
| (unknown) | 180 s | `sub_7A8700` |
| QoS ping send loop | 500 ms tick | 0x7C4B40 |
| In-battle stall flag | 120 frames | OnlineMainState (TRACE_SPEC) |

No transport keepalive exists below NetSys (XLLN's 0.5 s TCP keepalive is XLLN's own TCP-over-UDP).
A dropped TCP connection (recv 0 or error) is noticed at once by the remote peer tick.

## 6. Guest side of search, QoS and join (static; not in the host-only trace)

1. **Search** `SessionFinder::SearchEx` (0x7BE6D0 / C 0x7BDE70):
   `XSessionSearchEx(dwProcedureIndex (from the mode strategy), user 0, maxResults = min(2n, 25), numUsers 1,
   numProperties, numContexts, props @+0x1558 (24-B XUSER_PROPERTY), contexts @+0x14DC (8-B XUSER_CONTEXT),
   &cb, buf, &overlapped)`, called twice (size, then data). Contexts: `0x800A` GAME_TYPE = ranked flag,
   `0x800B` GAME_MODE = mode table 0xF84438. Properties: `0x10000002` = region (profile setting 0x10040005
   mapped through 0xE47AA0), `0x10000001` = `atol(version string 0x11CEE94)` (guess: build/version).
   The strategy adds more. Results: 92-B `XSESSION_SEARCHRESULT` (XSESSION_INFO 60 B: XNKID, host XNADDR,
   key; then open/filled slots, property and context arrays). By ID: `XSessionSearchByID` (0x7BE570 / C 0x7BDD10).
2. **QoS** `SessionFinder::QosLookup` (0x7BE170 / C 0x7BD910):
   `XNetQosLookup(n ≤ 10, apxna = &result.hostAddress, apxnkid, apxnkey, 0, 0, 0, cProbes 8, 32768 bps, 0, 0,
   &pxnqos)`, polled by `sub_7BDF50` (C 0x7BD6F0): per `XNQOSINFO` (24 B) — flag COMPLETE (1): median RTT
   `0xFFFF` → no bars, `≤70` 4 bars, `≤130` 3, `≤200` 2, else 1; DATA_RECEIVED (8): 12 bytes of host QoS data
   copied into the result; TARGET_DISABLED (4) → 0 bars. Then `XNetQosRelease`.
   Host side: `XNetQosListen(xnkid, data 12 B, 12, 0, flags)` with flags 9 (enable + 64000 bps, 0x7AFE00),
   6 / 4 (set data; Game strategy data = `{0, session+4, session+44}`, Partner `{1, 0, 1}`), 2 disable,
   0x10 release (literal values from the pushes; meaning per XNet flag bits).
3. **Join** (order is a guess from the code, to confirm with a guest trace): `XSessionCreate(flags, user,
   2, 0, &nonce, &XSESSION_INFO from the result, &ov, &h)` (0x7B8A60 / C 0x7B81F0) → comm connect to
   `hostAddress` (§3.1, initiator 1) → TCP JoinRequest (ch01 id00) → JoinReply → connect to every other member
   (§3.5) → `XSessionJoinLocal` (0x7B7A10) / `XSessionJoinRemote` (0x7B7840) with the members' XUIDs.

## 7. Ember's socket layer (design)

### 7.1 Shape

```
SFTK.exe ─ xlive.dll (Ember): XSocket* / XNet* / QoS ─┐ local link: TCP 127.0.0.1:L (control + streams)
                                                      │             UDP 127.0.0.1:L (datagrams)
SfxtSidecar.dll ─ GGPO ── UDP 127.0.0.1:G+seat ───────┤
                       stdin/stdout room lines ───────┤
                                                      ▼
                                   sfxt-bridge (one per game instance)
                                   QUIC star: guests ⇄ host; host relays guest⇄guest
```

- xlive.dll owns a **virtual socket table** (no Winsock sockets for game traffic). The bridge is the switch.
- The sidecar still spawns the bridge (room code, public list). The bridge prints `LINK <port>`; the sidecar
  passes it to xlive through an export (`EmberNet_SetLink(port)`; xlive and sidecar share the process). xlive
  connects lazily and retries.
- The bridge is the **addressing authority**: it assigns seats and computes every member's IN_ADDR and XNADDR,
  and tells all xlives (§7.3). xlive never invents an address.

### 7.2 Seats and virtual addresses

Seat = bridge member id (host 0, guests 1..3; up to 4 members, the Ember cap; the game allows 8 peers).
Generation `g` (1..255) = how many times the host has handed out that seat in this room.

- **IN_ADDR** of seat `s`: bytes `00 00 g (s+1)` in network order (shown `0.0.g.s+1`, host first seen as
  `0.0.1.1`). Never 0 or -1; a rejoiner gets a new `g`, so a stale `RemotePeer` (kept up to 45 s) never
  matches it (XLLN also gave sokiee a new id per rejoin).
- **XNADDR** (36 B), computed by the bridge, identical on every peer: `ina = inaOnline = IN_ADDR`,
  `wPortOnline = htons(1000)`, `abEnet = 'E' 'M' 00 00 g s`, `abOnline[20] = room nonce (8 B, from the host
  node id) ‖ seat ‖ g ‖ 'SFXT' ‖ 6 zero bytes`. Self-describing: `XNetXnAddrToInAddr` reads `ina` and checks
  the nonce; `XNetInAddrToXnAddr` returns the stored bytes for that IN_ADDR.
- **XNKID** = the room's session id (session spec); `XNetXnAddrToInAddr` accepts any XNKID of the current room.
- **Flow rule**: the Ember room (code or public list) is joined **before** the game enters LIVE online, so
  `XNetGetTitleXnAddr` returns the final XNADDR. Without a seat it returns PENDING (0) and the game waits
  (§3.3). A seat never changes while the game's CommSystem is up; changing rooms means leaving online mode.
- `XNetConnect(ina)` → 0; `XNetGetConnectStatus(ina)` → CONNECTED (2) while the member is up, PENDING (1)
  for an unknown-yet IN_ADDR of this room, LOST (3) after it left; `XNetUnregisterInAddr` → 0;
  `XNetGetEthernetLinkStatus` → active|100M|full duplex.

### 7.3 Local link protocol (xlive ⇄ bridge)

TCP 127.0.0.1:L, frames `[u32 LE len][u8 type][body]`:

| Type | Dir | Body |
|---|---|---|
| 0x01 HELLO | x→b | version, pid, requested seat (loopback hub only) |
| 0x02 SEAT | b→x | seat, g, IN_ADDR, XNADDR[36], room nonce |
| 0x03 MEMBER | b→x | seat, g, IN_ADDR, XNADDR[36], up/down, rtt ms |
| 0x10 TCP_OPEN | x→b | conn id, src port, dst seat, dst port |
| 0x11 TCP_INCOMING | b→x | conn id, src seat, src g, src port, dst port |
| 0x12 TCP_ACCEPTED / 0x13 TCP_REFUSED | both | conn id |
| 0x14 TCP_DATA | both | conn id, bytes |
| 0x15 TCP_FIN / 0x16 TCP_RESET | both | conn id |
| 0x20.. | | session/QoS records (XSESSION_INFO, QoS listen data, RTTs): session spec |

UDP 127.0.0.1:L (xlive's own ephemeral port, learned from its first packet): `[u8 kind][u8 seat][u16 src
port][u16 dst port][payload]`, kind 1 VDP, 2 UDP; `seat` = destination going out (0xFF = all others),
source coming in.

### 7.4 Mapping (member, port, protocol) onto the bridge

| Game traffic | Local link | Between bridges (per hop) |
|---|---|---|
| TCP :1000 connection (any pair) | TCP_* frames, conn id | **one QUIC bi-stream per virtual connection**; open header `'T' 2 src dst srcG dstG srcPort dstPort connId(u32)`; the far end answers 1 byte accept/refuse; then raw bytes; FIN = FIN, error = RESET_STREAM |
| VDP :1000 (lobby keepalives, battle inputs), VDP :1002 (QoS ping) | UDP kind 1 | QUIC datagram, 8-B header `ver/kind, src, dst, srcG, srcPort(BE), dstPort(BE)` |
| UDP :1001 broadcast (dest 255.255.255.255) | UDP kind 2, seat 0xFF | datagram to every other member's :1001 |
| GGPO (battle, 2-4 players + spectators) | — (sidecar's own UDP) | datagram kind 3; the bridge binds `127.0.0.1:G+s` for each remote seat `s`, so GGPO sees one address per remote player; replaces `!pair` |

- Star relay: a guest's bridge sends everything to the host; the host's bridge delivers to its own xlive or
  forwards to the destination guest (datagram: re-send; stream: open the matching stream to the destination,
  wait for its accept byte, relay it, then copy both ways). Direct guest⇄guest QUIC is a later optimisation
  (and the precondition for host migration).
- A destination with no listener on that port → REFUSED → the dialler's recv returns -1 WSAECONNREFUSED → the
  game closes (as a real refusal would). Member down → every stream to it RESET, its datagrams dropped,
  `XNetGetConnectStatus` LOST.
- Oversized datagrams: the game's max is 1200 + 8 B header, above Iroh's usual `max_datagram_size` (~1150-1200).
  If `len > connection.max_datagram_size()`, send it on a uni stream instead (one stream per datagram, reliable,
  rare). Observed sizes are 14-122 B.

### 7.5 What xlive's sockets must do (from §1-§3)

- Namespaces per protocol: VDP :1000, TCP :1000, UDP :1001, VDP :1002 coexist; several TCP sockets may bind
  :1000 (listener + every outgoing connection); bind never fails for a free virtual port.
- Nonblocking by FIONBIO; accepted sockets inherit it; the :1002 socket is blocking: `recvfrom` waits on an event
  and `XSocketClose` from another thread wakes it with WSAEINTR/ENOTSOCK.
- `send`/`sendto` **always take the whole buffer** (buffer internally, never partial, never WOULDBLOCK); cap
  at 1 MB per connection, then RESET.
- `connect` → -1 WSAEWOULDBLOCK, data sent before ACCEPTED is queued; `recv` before that → WOULDBLOCK;
  REFUSED → error. FIN from remote → recv 0.
- **Simultaneous open** (SELECT-SYNC): an existing member also dials a joiner once the host tells it of one (§3.5;
  it dials as soon as XNetGetConnectStatus says CONNECTED), so with any delay two members dial each other from :1000
  to :1000. A peer that dialled refuses the other's accept (RemotePeer vf10 C 0x7C6120, state 2) and leaves it open
  and unread, so two connections would be two black holes. As TCP does, the two opens make one connection: the dial
  takes the crossing INCOMING as its receive side (`Sockets.cxx`; LOBBY_HOOKS §12).
- `recvfrom` from-address = `{AF_INET, htons(src port), IN_ADDR(src seat)}`; `getpeername` = the same for TCP.
- `XSocketSelect` with read/write/except sets and timeout (the game uses `{0,0}`); `XWSAFDIsSet`.
- `XWSAGetLastError` per thread (the QoS threads run beside the main thread); the table is lock-protected.
- Datagram payloads pass through untouched (the VDP u16 header and voice are the game's business).
- `TCP_NODELAY`, `SO_BROADCAST`: accepted, no effect. Ordinal 8 (`XSocketGetSockOpt`) is in the ordinal list
  tail but not imported by the Steam exe: implement as SO_TYPE/SO_ERROR only.

### 7.6 Loopback mode (two to four instances on one PC)

`sfxt-bridge hub <L>`: a local switch with the same local-link protocol and no QUIC. Several xlives connect
to the same L; seats come from HELLO's requested seat (`SFXT_SEAT`) or connect order; seat 0 is the host. Same
xlive code path as the networked bridge, deterministic, no internet. For the Iroh path on one PC:
`host --local` / `join --local <ticket>` with relays off and the endpoint's direct `127.0.0.1` address in the
ticket (integration test with 4 local members).

### 7.7 Impairment hook

In every bridge and the hub, per destination seat and traffic class, applied at the **origin** bridge (so a
relayed guest⇄guest path is impaired once):

```
!impair <seat|*> [class=vdp|udp|ggpo|tcp|all] delay=<ms> jitter=<ms> loss=<pct> [burst=<len>]
SFXT_IMPAIR="1:delay=40,jitter=8,loss=2;*:class=ggpo,delay=20"   SFXT_IMPAIR_SEED=<n>
```

Datagrams: delay + uniform jitter (reordering allowed) + Bernoulli loss (or Gilbert bursts), seeded.
Streams: delay and jitter only, order kept (each chunk released at `max(prev, now + d)`). Same parameters as
Ember's `ggpo_delay_rollback_test` so the in-process and e2e results compare. The bridge reports measured RTT
per seat in MEMBER records (QUIC `rtt()`, summed over both hops for a relayed pair) for QoS lookups and the HUD.

## 8. Decisions this forces

1. Full mesh at the game level, star at the bridge: the bridge must route any seat to any seat for TCP, VDP
   and GGPO; `!pair` goes away.
2. One global address per member (seat + generation), owned by the bridge; Ember room before LIVE online.
3. xlive implements stream semantics itself (no Winsock), with never-partial sends and WOULDBLOCK-until-accepted.
4. A blocking-socket path and thread safety are required (QoS threads).
5. Reliable game TCP = one QUIC stream per virtual connection per hop; VDP/UDP/GGPO = QUIC datagrams with a
   stream fallback above `max_datagram_size`.

## Open questions

1. Community vftables and globals (CommSystem singleton 0x11D19B0, QoS object 0x1331D08, Socket vftable
   0xE46174) are not ported yet (`fix11.i64` not analysed; needs RTTI). Function ports above are byte-window
   matches only.
2. `Session_XLive::vf56` selectors 1/3/6/7: which messages a guest sends to other guests directly vs to the
   host only. The transport must allow both either way; this matters for bandwidth and for star latency.
3. KeepAlive's transport (VDP or TCP) and what refreshes the 45 s timer; whether a VDP-only stall of 45 s drops
   a player mid-battle when GGPO replaces the battle VDP stream.
4. Who ever sends to `{0,-1}` (UDP :1001 broadcast): System Link only? Trace saw none.
5. QoS ping interval (entry +0x40) and where it is set; trace shows ~1.4/s per peer.
6. Does the game tolerate a long XNetGetTitleXnAddr PENDING at bring-up (UI hang vs retry)? Runtime check.
7. Voice: whether to drop XHV voice bytes or carry them (they ride inside VDP datagrams already, so they would
   pass through untouched unless xlive's XHV stub produces none).
8. Iroh's actual `max_datagram_size` on relayed paths; whether 1208-byte VDP datagrams ever occur.
9. Guest join order and flags (XSessionCreate flags, JoinLocal/Remote timing) need a guest-side trace or a
   runtime log from Ember's xlive.
10. Host migration (`XSessionMigrateHost`, MigrateRequest/Reply) cannot work over a star whose hub is the
    leaving host: needs direct guest⇄guest QUIC, or the room ends with the host (current behaviour).
11. The game allows 6 session slots and 8 peers; Ember caps at 4 members: refuse the 5th at the bridge (FULL)
    and report full slots in search results (session spec).
