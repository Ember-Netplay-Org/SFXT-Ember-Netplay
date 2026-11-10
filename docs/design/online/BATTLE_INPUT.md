# SFxT native online: battle input path and the GGPO hook

Status: spec from static RE (2026-11-08). Nothing here has been run yet.

Sources: the Steam IDA database with RTTI names (`input-steam.i64`, a copy of `steam.i64`), Hex-Rays output of every function in Steam `0x826680..0x82A900`, and byte-window ports to Community Fix v1.1 (`fc1d9604`, file `fix11.exe`) made with `port_addresses.py`'s masked matcher.

Address conventions:
- **S:** is a Steam VA (unpacked 662b50cd). **C:** is a Community VA. Both are at base 0x400000.
- Each C: address below is a unique masked match, unless marked *(delta guess)*.
- Code in Steam `0x827000..0x82AFFF` sits at C: = S: - 0x51F0. The Input::Stream helpers near S:0x826B00 use - 0x5200. Vftables in `0xE3Fxxx` use - 0x5030.
- `D` means a `Battle::Input::Detail::Director` object. Offsets are bytes. `D[n]` in a decompiled snippet is a dword index (byte offset n*4).

## 1. Summary

- **Slots and rings.** The input director has **4 player slots** and **4 rings** of 0x800 entries x 16 bytes each. The memento is 4 x 0x8008 = 0x20020 bytes. The old note "2 players x 0x800 x 0x20" is wrong. The slot count is the size of the Battle::Request player vector: 2 for 1v1, 4 for pair play.
- **The game has its own rollback.** During **Fight** the online director runs in **mode 2**: local input runs ahead of the confirmed frame by up to 15 frames, remote input is predicted by repeating the last value, and a misprediction asks the battle to replay from the confirmed frame. Outside Fight (intro, KO, between rounds) it runs **mode 1**, which is a delay/lockstep handshake. The 120-frame rule caps how long the game may run without progress from the remote side.
- **The GGPO swap point.** It is not the lockstep gate (C:0x822710 is the replay/spectator *stream writer*). It is the director's **remote mask**: zero D+0x54 and move those slots into the local mask D+0x50. The online director then behaves exactly like the offline one:
  - it reads no VDP input records and sends none;
  - it never predicts and never asks for a replay;
  - every slot is written from D+0x2C, which the sidecar's existing readPads hook already fills from GGPO.
- **Same battle step.** The online battle runs the same `Battle::Detail::System::Update` (C:0x82BF50) through the online BattleEvents. The sidecar's UpdateHook / GgpoSave / GgpoLoad / GgpoAdvance / NetSimUpdate path applies as it is, given a few changes (section 7).

## 2. Objects and addresses

| Item | Steam | Community |
|---|---|---|
| `Battle::Input::Director` vftable (20 slots) | 0xE3EFEC | 0xE39FBC |
| `Input::Detail::Director` vftable (IMementoable) | 0xE3F034 | 0xE3A004 |
| `Detail::StateMachine` / `Detail::Director::Memento` vft | 0xE3F050 / 0xE3F060 | 0xE3A020 / 0xE3A030 *(delta guess)* |
| Offline{Pre, Post, Main}State vft | 0xE3F088 / 0xE3F0A0 / 0xE3F0B8 | 0xE3A058 / 0xE3A070* / 0xE3A088* |
| Online{PreUpdate, PostUpdate, Born, Wait, Main, Idle, Spectate}State vft | 0xE3F0D0 / 0E8 / 100 / 118 / 130 / 148 / 160 | 0xE3A0A0 / 0B8 / 0D0 / 0E8 / 100 / 118 / 130 (checked entry by entry) |
| `Input::Stream` vft | 0xE3F19C | 0xE3A16C *(delta guess)* |
| Input::Director ctor (allocates D, 0x20154 B) | 0x829D70 | 0x824B80 |
| Detail::Director ctor | 0x827FF0 | 0x822E00 |
| vf3 **Init** (online/spectator flags, states, stream) | 0x829A10 | 0x824820 |
| vf8 **Update** (delay, state machine, stall → pause) | 0x829790 | 0x8245A0 |
| vf9 **StepBegin** (offline local write, replay, output pads) | 0x82A7A0 → 0x82A290 + 0x827D50 | 0x8255B0 → 0x8250A0 + 0x822B60 |
| vf10 **StepEnd** (++frame) | 0x829060 → 0x828C10 | 0x823E70 → 0x823A20 |
| vf6 / vf7 record / restore internal memento (skipped in mode 2) | 0x829070→0x828D70 / 0x827D10 | 0x823E80→0x823B80 / 0x822B20 |
| vf0_o72 **message** (RoundStart, Ready, Fight, Finish, ...) | 0x829040 → 0x8287F0 (stdcall D, msg; ret 8) | 0x823E50 → **0x823600** |
| **Round reset** (stdcall D, key; ret 8) | 0x828230 | **0x823040** |
| **readPads** (thiscall D) → D+0x2C..0x3B | 0x828520 | 0x823330 (in the Build table) |
| OnlinePreUpdateState::Update | 0x827430 | 0x822240 (from the vft) |
| OfflinePreUpdateState::Update (0x82A440 + readPads) | 0x8274D0 | 0x8222E0 |
| Pre-update input check: replay/rollback request, spectator catch-up | 0x82A440 | 0x825250 |
| Receive VDP input/ready records | 0x829F40 | 0x824D50 |
| Send input record | 0x829240 | 0x824050 |
| Send ready | 0x8295B0 | 0x8243C0 |
| Mode-1 lockstep phase machine / mode-2 write ahead | 0x829E50 / 0x829E20 | 0x824C60 / 0x824C30 |
| Write the frame's local input (+ predict remote) | 0x827E10 | 0x822C20 |
| Ring write with rollback detection | 0x827A80 | 0x822890 |
| Ring upsert `(eax ring, edi frame; key, mask, valid)` | 0x4EDE30 | 0x4EE930 |
| "all slots in mask have (key, frame)" | 0x8276E0 | 0x8224F0 |
| Delay adaptation / ping sampling | 0x827630 / 0x829150 | 0x822440 / 0x823F60 |
| Stream writer (the "lockstep gate" in older notes) | 0x827900 | 0x822710 |
| Stream reader (spectator) | 0x827B70 | 0x822980 |
| Born / Wait / Main / Idle / Spectate Update | 0x8272A0 / 0x827180 / 0x827130 / 0x826EF0 / 0x8270F0 | 0x8220B0 / 0x821F90 / 0x821F40 / 0x821D00 / 0x821F00 |
| Wait Enter (sends ready) / Main Enter (resets counter) | 0x827410 / 0x826DD0 | 0x822220 / 0x821BE0 |
| Rounds played (`time state +0x200`), the ring key | 0xBB3F70 | 0xBAF340 |
| System::Update / directors' vf8 loop / flow scene update | 0x831140 / 0xB61AB0 / 0x8327A0 | 0x82BF50 / 0xB5CE90 / 0x82D5B0 |
| Online BriefingRoom / Endless BattleEvent vf8_o16; Versus vf8_o16 | 0xAD2190 / 0xAA44E0; 0x9ABD10 | 0xACDA10 / 0xA9FD50; 0x9A7460 |

`Input::Director` layout:
- +0x48 is the IMessageReceivable subobject (vftable_72).
- **+0x54** is `D*`, matching FINDINGS.
- +0x58 is D's deleter.

## 3. `Detail::Director` layout (D, 0x20154 bytes; same offsets on Steam and Community)

| Off | Meaning | Evidence |
|---|---|---|
| +0x04 | owner Input::Director | ctor |
| +0x08 | StateMachine* (heap object: +4 D, +8 current state, +0xC previous, +0x10 pre-update state, +0x14 post-update state) | ctor, 0x47E360 runs pre, current, post |
| +0x10 | **online** (battle param `+0x24 == 1`) | Init |
| +0x14 | **spectator** (online and no player of type 0) | Init |
| +0x18 | input delay, frames (starts at 1, adaptive) | 0x827630 |
| +0x1C | maximum lead/delay = 15 | ctor |
| +0x20 | "skip this frame's local write" (delay shrink, every 60 frames in mode 2) | 0x827630 |
| +0x24 | **key** = rounds played (0, 1, ...); **7** from Init until the first RoundStart. This is the "flags 07/00" byte in the TRACE records. | Init calls reset(D, 7); RoundStart calls reset(D, 0xBB3F70()), which returns time state +0x200 |
| +0x28 | slot count = Request player vector size (96 B entries) | Init: `(v3[34]-v3[33])/96` |
| +0x2C | u32[4] local pads read this update (readPads) | 0x828520 |
| +0x3C | u32[4] **pads the battle uses this frame** (ring entry at the current frame) | 0x827D50 |
| +0x4C | human mask (player type 0 local, 1 remote) | reset |
| +0x50 | locally fed mask (types 0, 2, 3) | reset |
| +0x54 | **remote mask** (type 1) | reset |
| +0x58 | **current frame** (0 at each reset, ++ in vf10) | 0x828C10 |
| +0x5C | next frame to write local input (1 at reset) | 0x827E10 |
| +0x60 | **confirmed frame**: every human slot has a valid entry below it | 0x827A80 |
| +0x64 / +0x68 | consecutive stalled updates / update counter | 0x829790 |
| +0x6C | replay-record cursor; +0x70 Ready frame, +0x74 first Fight frame, +0x78 Finish frame, +0x7C/+0x80 replay jump (round, frame) | 0x8287F0, 0x82A440 |
| +0x88 | **mode**: 1 = lockstep/delay, 2 = predict + rollback (set by "Fight" when online and not a spectator) | 0x8287F0 |
| +0x8C / +0x90 | mode-1 phase (1, 2, 3) / phase counter | 0x829E50 |
| +0x94 | u32 ready bits per key (`+0x94 + 4*key`, keys 0..7) | 0x8295B0, 0x827180 |
| **+0xB4** | **rings[4]**, 0x8008 B each: `entry[0x800] {u32 key, u32 frame, u32 mask, u32 valid}`, +0x8000 end (write) index, +0x8004 start index. 0x7FF wrap. This is the whole memento (0x20020 B). | vf3/vf4 memcpy `this+0xB4`, ring ctor 0x4EDDC0 |
| +0x200D4 / +0x200D8 / +0x200DC | ping ring index / count / 8 floats (one sample every 60 updates) | 0x829150 |
| +0x20104 | ping, ms (float); delay target = ceil(ping x 0.06 x 0.5), clamped to 1..15 | 0x827630 |
| **+0x20108** | **stall**: this update's frame cannot run | the states, 0x829790 |
| +0x2010C | frame-notify flag | 0x828C10 |
| +0x20110 / +0x20114 / +0x20118 | **native rollback request** / from frame / frame count | 0x827A80, 0x82A440 |
| +0x2011C / +0x20120 / +0x20124 | Input::Stream* / deleter / stream-write cursor | Init, 0x827900 |
| +0x20128 | between Fight and Finish/RoundStart | 0x8287F0 |
| +0x2012C | internal GameMementoKey (50 slots) for vf6/vf7 | 0x828D70 |

Player types in the Request player vector (entry +0x1C): 0 local human, 1 remote human, 2/3 CPU. readPads reads only types 0/2/3 with device (+0x20) ≥ 0, so the pad of a remote slot reads 0.

## 4. One battle frame (call order)

Inside `System::Update` (C:0x82BF50; control struct System+0x54: [5] pause mask, [6] release, [8] frames per update, [9] substeps):

1. `0xB61AB0` (S) calls every director's **vf8**. For input this is **Update 0x829790**:
   - when offline and paused (accessor vf92(15)), it returns;
   - `0x829150`: a ping sample every 60 updates, then delay adaptation 0x827630;
   - the state machine runs **pre-update, current state, post-update**;
   - stall = D+0x20108. It goes to accessor `vf80(16, stall)`, which sets or clears **pause bit 0x10**. The step loop below is skipped while any pause bit is set, so a stall holds the frame. D+0x20108 is then cleared.
2. `0x8327A0` runs the Battle Flow scene machine. Scene changes reach the directors as messages: input gets RoundStart / RoundJump / MatchRestart / MatchReset / Ready / Fight / Finish through **0x8287F0**.
3. If not paused, for each substep:
   - directors' **vf9**. For input: `0x82A290`, which in offline mode or with no remote slot writes the local input, `0x827E10(D, 0)`, then records the replay. Then `0x827D50` copies the ring entries at (key, D+0x58) into **D+0x3C**.
   - actors' vf8. The fighters consume D+0x3C.
   - jobs.
   - directors' **vf10**. For input this does ++D+0x58.

(The vf8 loop at 0xB61AB0 is read from the code: it walks the map at manager+36 and calls vf+0x20. That it is called with the DirectorManager is a guess.)

Pre-update states, chosen in Init:
- **players online**: OnlinePreUpdate 0x827430. It runs:
  1. **receive** 0x829F40, only if D+0x54 ≠ 0;
  2. OfflinePreUpdate: 0x82A440 (rollback request, spectator catch-up), then **readPads**;
  3. if D+0x54 ≠ 0 and the state id is 3 (Main): mode 1 → 0x829E50, mode 2 → 0x829E20. Both end in **send** 0x829240;
  4. the **stream writer** 0x827900.
- **offline, and spectators**: OfflinePre/OfflinePost.

### Current states (state machine slot +8)

- **Born** 0x8272A0 → Spectate if D+0x14, else Wait. stall = 0.
- **Wait** 0x827180, Enter 0x827410 (sends ready for the key). Moves to Main when `(D+0x4C & ready[key]) == D+0x4C`. stall = 1 on every Wait update.
- **Main** 0x827130 (C:0x821F40):

  ```c
  ok = all_have(D, D->humans /*+0x4C*/, D->key, D->frame /*+0x58*/, /*valid*/0);
  ++st->count; if (D->confirmed /*+0x60*/ != st->last) { st->last = D->confirmed; st->count = 0; }
  if (st->count >= 120) ok = 0;
  D->stall /*+0x20108*/ = !ok;
  ```

  The 120 count lives in the state's **static singleton** (Steam `dword_13319BC`), not in D. It counts updates without progress on the confirmed frame. In mode 2, entries that are only predicted pass the check (valid is not tested), so the rule caps how far prediction may run ahead.
- **Idle** 0x826EF0: stall = 0. Entered on Finish when the battle is over (guess).
- **Spectate** 0x8270F0: stream reader 0x827B70, then stall = !all_have(humans, key, frame, 0).

## 5. Ring writes, the wire records, delay, the native rollback

**Local writes.** `0x827E10(D, predict)` handles frame f = D+0x5C. For each slot j:
- if j is in D+0x50: `0x827A80(f, D, j, key, D+0x2C[j], valid=1)`;
- else, with predict set and no entry yet: write the slot's value at f-1 with valid=0.

It then does ++D+0x5C. After a reset, frame 0 is prefilled with mask 0, valid 1, so **every mode has a built-in 1-frame lag**: the pads read in update n are used at frame n+1. Offline works the same way.

**0x827A80** (frame, slot, key, mask, valid):
- In mode 2, when a valid write lands in [D+0x60, D+0x58] (frames already simulated) and the existing entry was a prediction with another mask (0x827820), it sets the rollback request: D+0x20110 = 1, from = confirmed - 1, count = current - confirmed. It also propagates the new value into later predicted entries (0x8277A0).
- When frame == D+0x60 and every other human slot is valid there, it does ++D+0x60.
- Last, it upserts the entry (0x4EDE30).

**The replay.** `0x82A440` passes a pending request to accessor `vf124({key, from}, count)` (a native resimulation, guess), then sets D+0x58 = from + 1. Steam's Input::Director vf6/vf7 (memento) do nothing while mode == 2: in Fight the game's own rollback keeps the rings live and does not rewind them.

**Mode 1 (intro, between rounds).** 0x829E50 cycles phases 1 → 2 → 3:
- phase 1: the remote slots are valid at the current frame → write local;
- phase 2: wait for remote;
- phase 3: local is valid up to current + D+0x18 (delay) → write.

So **delay = D+0x5C - D+0x58**, built up to D+0x18 frames before Fight, and mode 2 keeps that lead. In mode 2, 0x829E20 writes local (and predicts remote) while `D+0x5C < D+0x60 + 15` and `!D+0x20`.

**Wire records** (sent by 0x829240, channel 3, all integers big-endian). This matches the TRACE `03 00 11 ...` records:

```
[u8 slot][u8 key][u8 kind=1][u32 first = max(D+0x5C-1-2, 0)][u32 ack = D+0x60, or -1 on a resend][u16 mask] x 1..3   (only valid entries, frames first..first+2)
[u8 slot][u8 key][u8 kind=0][u8 sub=0]                                                                                 (ready; 0x8295B0 sends one per slot 0..count-1 and sets every slot's bit)
```

The receiver 0x829F40 handles them as follows:
- kind 1 with ack ≥ 0: it resends its own inputs from frame ack (`0x829240(key, ack+2, ..., ack=-1)`). That is the "N, N-2, N+2" pattern in the trace. It then writes each mask with `0x827A80(first+i, D, slot, key, mask, 1)`.
- kind 0: it sets `ready[key+sub] |= 1 << slot`.

The wire masks are 16-bit; the ring holds 32-bit.

**Spectators (native).** Init creates an `Input::Stream` (0x8002C B: a 0x80000 B buffer of 12-byte records `[u16 key][u16 frame][4 x u16 mask]`, big-endian). Every machine gets a provider; a spectator also gets a receiver.
- Players' 0x827900 (C:0x822710) writes every frame from D+0x20124 up to D+0x5C, but only when all slots are valid there.
- A spectator runs Offline pre/post plus the Spectate state. It reads the records into its rings (raising D+0x60), stalls on a missing frame, and fast-forwards (accessor vf120(2)) when ≥ 30 frames behind.

**Round reset 0x828230 / C:0x823040** (on Init with key 7, RoundStart, RoundJump, MatchRestart/MatchReset):
- sets key; clears the pads at +0x2C/+0x3C; frame = 0; next = 1; confirmed = 1 (see below);
- sets mode = 1 and phase = 1, and rebuilds the masks from the player types;
- **when not a spectator**: wipes the rings and prefills frame 0;
- enters Born (online) or OfflineMain.

The XLLN quick patch is at C:**0x82309D** = S:0x82828D. It changes `74 05` (jz) to `eb 05` (jmp) in:

```
cmp [ebx+14h], edi ; jz set ; cmp ecx, 7 ; jnz skip ; set: mov [ebx+60h], 1
```

Originally a spectator's confirmed frame was reset only at key 7 (battle start). From round 2 it kept the previous round's count while the frame restarted at 0. The patched jmp resets it every round. **Community fc1d already has `eb` (verified in the bytes).**

## 6. Same System, same update path as offline

- Online BattleEvents call the battle object's vf3, which is `System::Update`:
  - BriefingRoom::BattleEvent::vf8_o16 (C:0xACDA10): `if (!this[+144]) (this+2200)->vf3()`;
  - EndlessBattle (C:0xA9FD50): `(this+152)->vf3()`, every update;
  - Versus offline (C:0x9A7460) does the same through `(this+136)->vf3()`, gated by the event's vf10.
- Detours on C:0x82BF50 therefore catches online battles with no new hook. Whether the object is a `Battle::Detail::System` (vft C:0xE39CEC) is checked at runtime by the sidecar's first "battle System" log line *(guess until run)*.
- Differences that matter:
  - an online battle is never paused by the BattleEvent (no vf10 gate);
  - the input director is online (D+0x10 = 1) and runs mode 2 in Fight;
  - pause bit 0x10 holds frames on a stall.

## 7. GGPO integration (decisions)

### 7.1 Neutralise the game's input exchange: zero the remote mask

**Hook C:0x823040 (round reset, stdcall D, key, ret 8)**, active only in a netplay battle.

- **Pre:**
  - if D+0x14 (spectator), remember "this machine spectates" and set D+0x14 = 0. The reset then wipes and prefills the rings, and Born goes to Wait instead of Spectate;
  - remember the original D+0x50 (this machine's local slots) for LivePad.
- **Call the original.**
- **Post:**
  - `D+0x50 = (1 << D+0x28) - 1`, `D+0x54 = 0`, and `D+0x94 + 4*key = D+0x4C`, so Wait passes without the remote ready bits;
  - leave D+0x4C as it is. Alternative: set it to 0, which makes the Wait and Main checks trivially true.

Effects, all read from the code above:
- 0x829F40 returns at once (`if (this[21])`): received VDP input records are never read.
- The mode-1 and mode-2 branches in OnlinePreUpdate are skipped (`if (a1[21])`): **0x829240 is never called, so no VDP input records are sent**. Only the per-round ready (0x8295B0, 4-byte records) remains.
- 0x82A290 writes **every** slot from D+0x2C at D+0x5C, as offline does. No predicted entries are made, so 0x827A80 never raises the native rollback request.
- D+0x60 advances every frame, so Main's 120 counter resets every frame and never fires.
- The only stalls left are the one Wait update per round, which is deterministic on all peers.

**Hook C:0x823600 (message, stdcall D, msg, ret 8)**, post: if netplay and D+0x88 == 2, set it to 1. Forcing mode 1 keeps the input rings in the memento (vf6/vf7 skip in mode 2) and gives the sidecar exactly the offline setup it was proven on. Without it, a rolled-back peer's rings are not rewound. The upserts would probably still converge, but this is unproven.

**Optional:** hook C:0x822710 (stream writer) to return in a netplay battle. Its cursor D+0x20124 is not rewound, so it would publish frames a rollback later changed. No one reads it once spectators use GGPO (7.4). See also open question 5.

**The xlive.dll side:** with the hooks in place, nothing needs to be dropped. As defence, drop VDP :1000 TLV channel-3 records with kind 1 during a netplay battle. Keep channel 1 (keepalive 0x0218), the :1002 pings and TCP.

### 7.2 Feeding GGPO's inputs

- Keep **ReadPadsHook on C:0x823330** as it is. It overwrites D+0x2C[0..3] with GGPO's synchronized pads; 0x827E10 then writes them and 0x827D50 hands them to the fighters a frame later.
- Changes:
  - `g_ggpoPads` must fill all `D+0x28` slots (now `{p0, p1, 0, 0}`);
  - `LivePad()` must read the **local slots** (the D+0x50 saved before the override, i.e. type 0 players), not slot 0. A spectator has none;
  - `RecordFramePads`, the desync log and `BotPads` use 2 pads; extend them to 4.
- **GGPO players = machines, not slots.** GGPO's p2p backend maps one endpoint to one player, so a local pair (two humans on one PC, pair play) cannot be two GGPO players there. Instead:
  - input = `u16 pad[4]` (8 bytes);
  - each machine fills the slots it owns (its type-0 players) and leaves the rest 0;
  - after `ggpo_synchronize_input`, the slot pads are the OR of all machines' inputs.

  This covers 1v1 (2 machines), 2v2 with 4, 3 (one local pair) or 2 machines, and GGPO's 4-player limit. Masks fit in 16 bits; the wire already truncates to 16.
- **Delay:** GGPO's frame delay (`ggpo_set_frame_delay`, the sidecar's 2..4 from ping or the room setting) replaces D+0x18, which is now unused. The director's built-in 1-frame lag stays and is part of the deterministic sim, as offline.

### 7.3 Frame numbering

- GGPO counts from 0 per session; the sidecar opens a fresh session per battle (OpenSession). The director's own frame (D+0x58) and key (D+0x24) reset at every RoundStart.
- Both live in the window the sidecar saves per GGPO frame, `g_padRing` = D+0x10..+0x100. It covers +0x24..+0xB0: key, frames, masks, mode, phase, ready bits. They are restored with each rollback, so **no mapping between GGPO frames and game frames is needed**. Mementos stay keyed by the GGPO frame (`RecordAll(frame)`).
- Not saved:
  - the state machine's current state (heap object at D+8);
  - Main's static counter;
  - D+0x20100.. (stall, rollback request, stream cursor).

  They only change at round boundaries or never under the override. The sidecar already refuses rollbacks across a ring wipe and simulates the intro on zero pads.

### 7.4 2, 3 and 4 humans plus spectators in one GGPO session

- `ggpo_start_session(..., numPlayers = playing machines (2..4), inputSize = 8, ...)`.
- One LOCAL player for this machine, one REMOTE per other playing machine, reached through its bridge endpoint.
- The GGPO **host** is the playing machine with the lowest slot, not necessarily the GFWL session host: the trace shows a host that only spectated.
- **Spectators:** GGPO spectators of that host (`ggpo_add_player(SPECTATOR)` on the host, `ggpo_start_spectating` on the spectator). On the spectator machine, the reset pre-hook clears D+0x14, so the director runs offline-style through Wait → Main with all slots local. The readPads hook writes GGPO's confirmed inputs; a spectator never rolls back. The game's native Spectate path (Input::Stream) is not used.
- The slot → machine map comes from the Request player vector, which the native lobby builds (type 0 = this machine), plus the xlive session's member map.
- Pacing on the worst rift among the remote handles (SFXT_ONLINE.md). The `sum` desync lines go to every playing machine and are compared per sender.

### 7.5 What of the sidecar applies, and which hooks stay

The same `System` and the same object maps, so they apply unchanged:
- UpdateHook (C:0x82BF50);
- NetSimUpdate (sim RNG stream, x87/SSE control, zero pads outside Fight, stub sounds);
- GgpoSave / GgpoLoad / GgpoAdvance (RecordAll/RestoreAll, RecordExtra/RestoreExtra, pad window, RNG, scene request, HUD cache);
- the sound stubs;
- HudResync;
- FinalizeChecksums and Desync;
- MatchSeedHook (both peers seed 0x5EED0000; harmless if the native flow already agrees).

Each input-ring memento is hashed through `SaveStates` (vf3 copy, no mode check).

Changes:
1. Detect an online battle in `Update()` on a new System:
   - find the Input::Director in the DirectorManager by vftable (C:0xE39FBC, a new Build field), `D = [dir+0x54]`;
   - netplay = `D+0x10` and an Ember online session;
   - `TakeForcedBattle()` no longer decides.
2. New Build fields:
   - `inputDirectorVftable` (S:0xE3EFEC / C:0xE39FBC);
   - `inputRoundReset` (S:0x828230 / C:0x823040);
   - `inputMessage` (S:0x8287F0 / C:0x823600);
   - optional `inputStreamWrite` (S:0x827900 / C:0x822710).
3. Open the GGPO session per battle from the native session's members instead of the room's `NetPair`, with N machines and 8-byte inputs.

Hooks:
- **Stay:** UpdateHook, ReadPadsHook, the sound hooks, HUD change/cancel, MatchSeed, Integrity, FrameEnd (pacing), the D3D overlay, Title waits (harmless).
- **Retire with the forced Versus** (Match.cxx, milestone 5): SlotInfo, Finished, StageLookup/StageFinished, VersusStarted (+ StartLoad SyncSetting), GetLastChara, FlowRow, VersusCreated, the Versus BattleEvent result menu, and the top-menu online item. **The top-menu online item must stop opening the room overlay**, or the native online flow cannot be entered. They already do nothing without ForceMatch, apart from the online-item route.
- **Keep:** PadUpdate (HoldMenuPads for the overlay).

## 8. Evidence (short)

`Detail::Director` vf3 / vf4 (memento):

```c
memcpy(memento + 4, this + 0xB4, 0x20020);   // and back. vf0 (size) = 0x20030
```

Ctor (S:0x827FF0):

```c
memset(this + 0xB4, 0, 0x20020);
for (i = 3; i >= 0; --i) { ring_ctor(p); p += 0x8008; }   // 4 rings
```

Init (S:0x829A10):

```c
D->online = D->spectator = (param[9] == 1);
D->count = (param[34] - param[33]) / 96;
for (each player) if (player.type == 0) D->spectator = 0;
// online and not spectator: OnlinePre/OnlinePost, else Offline; then reset(D, 7)
```

Messages (S:0x8287F0, strings in the function):

```
"RoundStart" -> reset(D, rounds_played()); "Ready" -> +0x6C = +0x70 = frame;
"Fight" -> if (online && !spectator) mode = 2; "Finish" -> mode = 1, phase = 1 (maybe Idle)
```

Main state (C:0x821F40 bytes): `... e8 91 05 00 00 8b 4f 60 ff 46 04 ... 83 7e 04 78 7c 02 33 c0 ... 89 8f 08 01 02 00`. That is the call to 0x8224F0, the read of confirmed +0x60, the counter against 0x78 = 120, and the write to +0x20108.

Patch bytes:
- S:0x82827F `b8 01 00 00 00 89 7b 58 89 43 5c 39 7b 14 74 05 83 f9 07 75 03 89 43 60`
- C:0x82308F `... 39 7b 14 eb 05 ...`

## Open questions

1. **What accessor vf124/vf120/vf80/vf60/vf92 are.** The accessor is reached through D's owner via 0x4EDDA0 → 0x452F00 (a weak_ptr lock). The guesses: vf124 is the native resim, vf120 the speed, vf80 the pause bit, vf60 the battle channel, vf92 is-paused. They are not needed by the design, which never triggers them; confirm vf80 = pause mask at runtime (bit 0x10 on System+0x54 +0x14).
2. **Is the native mode-2 rollback really active in retail online?** It decides only how the game behaved before, not the design. Check: log D+0x88 and D+0x20110 in a native match (milestone 1).
3. **The Wait ready handshake when the battle channel is missing.** 0x8295B0 sets the bits only when accessor vf60 returns a channel. The post-reset ready-bit write covers it; verify that Wait → Main happens on every peer in the same update.
4. **Whether the native flow tolerates a battle with no input traffic.** Possible failures: timeouts on the VDP battle channel, NetSys peer-lost checks while only keepalive/ping flow, Endless/rematch sync on battle end. Test in milestone 3 with the trace counters.
5. **The replay recorder in 0x82A290** (Steam calls 0x823040 / 0x823110 / 0x822F00; names collide with Community addresses). It records frames from +0x6C, a cursor the pad window rewinds. Does a rollback append duplicate frames to a saved online replay? Possibly keep +0x6C behind the GGPO-confirmed frame. **Answered (REPLAY, 2026-11-09): yes.** The recorder is `Battle::ReplayIO` (a singleton outside every memento; global S 0x11CD638 / C 0x11C7430): 4 slots x 5 round streams, each through a 32-byte run-length codec, slot state +0x8C (0 idle, 1 record, 2 play). The input step appends frames from +0x6C via ReplayIO vf8 (S 0x823040 / C 0x81DE40) and stops it at the Finish frame (S 0x823110 / C 0x81DF10); `Replay::Director` (S 0xE3F32C / C 0xE3A2FC) counts each slot's recorded or played frames at +0x58..+0x64 (its memento), the playback index read only in state 2 (S 0x822F00 / C 0x81DD00). The lab with the recorder started (`SFXT_LAB_RECORD=1`) showed every 8-frame rollback appending 8 duplicate frames, and a rollback across a KO replaying the last Fight frames with recording stopped, leaving the counters one short (the M3 150/30/3 desync). The sidecar now saves the slots, the recorded round's codec and the counters with each frame (Sidecar.cxx `ForEachReplayExtra`): recorded frames equal frames played, 0 recorder diffs and 0 checksum diffs over 5 KO crossings.
6. **The player vector in 2v2 / pair play and in a 3-member session.** In the trace, the remote-vs-remote records carried slots 01/02, not 00/01. Is the vector longer than 2, with the spectating host counted, or are slots session indices? Check D+0x28 and the types in a 3-member and a pair-play session before fixing the slot → machine map.
7. **Community vftables marked *(delta guess)*** (StateMachine, Memento, OfflinePost/OfflineMain, Stream, System 0xE39CEC): read them in `fix11.i64` once its analysis is done.
8. **The order of Ember's 8-byte input versus 4 x u16 against the GGPO fork's input-repair patches**: do any of them assume 4-byte inputs?
9. **0xB61AB0's argument:** whether it is the DirectorManager (so input vf8 runs once per Update before the flow and step loop) is read from code shape only; confirm with a breakpoint or log.
