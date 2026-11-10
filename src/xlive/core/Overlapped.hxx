// XOVERLAPPED completion (XLIVE_API §3, BUILD_PLAN D11). Every Ember op finishes before it returns, so there is no
// pump thread: with an XOVERLAPPED the result goes into the struct and the call returns 997; without one the call
// returns the result itself. The game polls InternalLow from its main thread and treats anything but 997 as done,
// so InternalLow is written last, after InternalHigh and dwExtendedError, with a full barrier.
//
// The three overlapped ordinals (1082, 1083, 5254) only read the struct, so they also answer the offline ordinals that
// return at once and leave the struct alone (§10b): the game zero-fills it, and InternalLow 0 reads as done.
#pragma once

#include "XliveTypes.hxx"

namespace xlive {

// Finishes an op. ov null: returns win32. Otherwise fills ov (result into InternalHigh, extended into
// dwExtendedError, then win32 into InternalLow), sets ov->hEvent if given, and returns 997.
DWORD CompleteOverlapped(PXOVERLAPPED ov, DWORD win32, ULONG_PTR result = 0, HRESULT extended = S_OK);

bool OverlappedPending(const XOVERLAPPED& ov);

// 1082: dwExtendedError; else HRESULT_FROM_WIN32(InternalLow) for a failed op; 996 as an HRESULT while pending.
HRESULT OverlappedExtendedError(const XOVERLAPPED* ov);
// 1083: InternalLow, with *result = InternalHigh; 996 while pending unless wait.
DWORD OverlappedResult(const XOVERLAPPED* ov, DWORD* result, BOOL wait);
// 5254: a pending op is marked cancelled (1223); a finished one is left as it is. Always 0. XCancelOverlapped first
// calls SessionModule::CancelSearch, so a waiting search's thread does not complete the op after this.
DWORD CancelOverlapped(PXOVERLAPPED ov);

} // namespace xlive
