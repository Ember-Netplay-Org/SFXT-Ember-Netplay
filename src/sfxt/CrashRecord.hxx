#pragma once

// The sidecar's crash record (FRaccie's Bugsink #2: twelve "last run crashed" logs ended with no crash line, because a
// first-chance access violation was all the sidecar logged), on the library's portable model (common/CrashReport.hxx,
// common/CrashDump.hxx) as SFV Ember's src/mod/CrashRecord does it (the handler chain is the same in both: a library
// recorder both products configure is the follow-up, EMBER_NETPLAY_RUNS.md part 7). What a crash of SFTK.exe leaves, on THIS machine only:
// nothing is sent anywhere; a report is the player's to make.
//
// Each kind leaves, in this order: the record, Product().crashLog (sfxt-crash.log) in the data folder, written with
// WriteFile from static buffers (the header line: kind, code, module+offset, thread; the registers, the code bytes and
// the code addresses on the stack); for a fault with exception pointers a dump, Product().crashDumpPrefix + time + pid,
// written by a thread of the record's own (SFxT's launcher has no dump channel; a stack overflow leaves the faulting
// thread no stack for it), the newest three kept; then the "crash:" lines in sfxt.log, flushed, last because the log
// takes a lock and the heap. The kinds:
//   unhandled_exception  any thread, through the unhandled-exception filter (taken back at the first frame)
//   heap_corruption      0xC0000374, seen first-chance by a vectored handler (the filter never sees it)
//   stack_overflow       0xC00000FD, first-chance
//   purecall             the game's CRT (its encoded handler slot, set at the first frame) and the sidecar's
//   terminate, abort, invalid_parameter   the sidecar's CRT
//   ggpo_assertion       GGPO's assertion handler (the session leaves it to its host: this record)
// First-chance access violations the game may handle itself are logged as before (the first four, with the stack),
// without a record. Faults on purpose, to prove each kind: lab/DevFault (SFXT_DEV_FAULT, lab builds).

namespace sfxt::crash {

// Once, in DllMain, after the log opens: the handlers, the record's and the dumps' paths.
void Install();
// Each presented frame, on the game thread: at the first, the game CRT's purecall slot (the CRT writes it after
// DllMain) and the filter taken back.
void Frame();

} // namespace sfxt::crash
