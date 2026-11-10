#include "Overlapped.hxx"

namespace xlive {
namespace {

volatile LONG* InternalLowOf(PXOVERLAPPED ov) { return reinterpret_cast<volatile LONG*>(&ov->InternalLow); }
static_assert(sizeof(XOVERLAPPED::InternalLow) == sizeof(LONG), "InternalLow is swapped as a LONG");

DWORD ReadInternalLow(const XOVERLAPPED& ov) {
	return static_cast<DWORD>(*reinterpret_cast<const volatile LONG*>(&ov.InternalLow));
}

} // namespace

DWORD CompleteOverlapped(PXOVERLAPPED ov, DWORD win32, ULONG_PTR result, HRESULT extended) {
	if (!ov) return win32;
	ov->InternalHigh = result;
	ov->dwExtendedError = static_cast<DWORD>(extended);
	// The exchange is a full barrier: a thread that sees the new InternalLow sees the two fields above too.
	InterlockedExchange(InternalLowOf(ov), static_cast<LONG>(win32));
	if (ov->hEvent) SetEvent(ov->hEvent);
	return kErrorIoPending;
}

bool OverlappedPending(const XOVERLAPPED& ov) { return ReadInternalLow(ov) == kErrorIoPending; }

HRESULT OverlappedExtendedError(const XOVERLAPPED* ov) {
	if (!ov) return E_INVALIDARG;
	if (OverlappedPending(*ov)) return HRESULT_FROM_WIN32(kErrorIoIncomplete);
	if (ov->dwExtendedError) return static_cast<HRESULT>(ov->dwExtendedError);
	return HRESULT_FROM_WIN32(ReadInternalLow(*ov));   // S_OK for 0
}

DWORD OverlappedResult(const XOVERLAPPED* ov, DWORD* result, BOOL wait) {
	if (!ov) return ERROR_INVALID_PARAMETER;
	while (OverlappedPending(*ov)) {
		if (!wait) return kErrorIoIncomplete;
		// The only Ember op that stays pending is a guest's search waiting for the room host (Search.cxx, XLIVE_API
		// §6.2); its waiter thread completes it, or it is cancelled.
		if (ov->hEvent) WaitForSingleObject(ov->hEvent, INFINITE);
		else Sleep(1);
	}
	if (result) *result = static_cast<DWORD>(ov->InternalHigh);
	return ReadInternalLow(*ov);
}

DWORD CancelOverlapped(PXOVERLAPPED ov) {
	if (ov) InterlockedCompareExchange(InternalLowOf(ov), static_cast<LONG>(kErrorCancelled), static_cast<LONG>(kErrorIoPending));
	return ERROR_SUCCESS;
}

} // namespace xlive
