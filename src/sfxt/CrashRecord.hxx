#pragma once

// The sidecar's crash record (FRaccie's Bugsink #2: twelve "last run crashed" logs ended with no crash line, because a
// first-chance access violation was all the sidecar logged), on the library's portable model (common/CrashReport.hxx,
// common/CrashDump.hxx) as SFV Ember's src/mod/CrashRecord does it. What a crash of SFTK.exe leaves, on THIS machine only:
// nothing is sent anywhere; a report is the player's to make.
//
// Each kind leaves a "crash:" line in sfxt.log (flushed) and the record, Product().crashLog (sfxt-crash.log) in the data
// folder: the header line (kind, code, module+offset, thread), the registers, the code bytes and the code addresses on
// the stack. A fault with exception pointers also leaves a dump, Product().crashDumpPrefix + time + pid (the game writes
// it: SFxT's launcher has no dump channel), the newest three kept. The kinds:
//   unhandled_exception  any thread, through the unhandled-exception filter (taken back at the first frame)
//   heap_corruption      0xC0000374, seen first-chance by a vectored handler (the filter never sees it)
//   stack_overflow       0xC00000FD, first-chance, on the overflowing thread's guaranteed reserve
//   purecall             the game's CRT (its encoded handler slot, set at the first frame) and the sidecar's
//   terminate, abort, invalid_parameter   the sidecar's CRT
//   ggpo_assertion       GGPO's assertion handler (the session leaves it to its host: this record)
// First-chance access violations the game may handle itself are logged as before (the first four, with the stack),
// without a record.
//
// SFXT_DEV_FAULT=<kind>[,<seconds>] (developer): <seconds> (default 20) after the first presented frame, the game thread
// faults on purpose: av, thread (an access violation on a thread of the sidecar's own), heap, stack, abort, terminate,
// purecall, parameter, hang (the frame pump sleeps 8 s: the hang watchdog's line).

namespace sfxt::crash {

// Once, in DllMain, after the log opens: the handlers, the record's and the dumps' paths.
void Install();
// Each presented frame, on the game thread: the game CRT's purecall slot at the first (the CRT writes it after DllMain),
// and the developer's fault when it is due.
void Frame();

} // namespace sfxt::crash
