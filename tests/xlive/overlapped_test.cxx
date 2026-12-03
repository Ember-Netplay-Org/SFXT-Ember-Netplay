// XOVERLAPPED completion (XLIVE_API §3, D11): an op with an overlapped returns 997 already done, InternalLow is
// written last (a watcher thread that sees it change sees the other fields final), the result reads back through
// 1083 without ever giving 996, the extended error is 0 on success and the HRESULT on failure, Cancel leaves a done
// op alone, and the event is set.
#include "Api.hxx"
#include "Overlapped.hxx"
#include "test_support.hxx"

#include <atomic>
#include <cstring>
#include <thread>

using namespace xlive;

namespace {

constexpr DWORD kStale = 0xDEADBEEF;

void InternalLowIsWrittenLast() {
	// Each round a watcher spins on InternalLow, as the game's main thread polls it, while this thread completes.
	for (int round = 0; round < 200; ++round) {
		XOVERLAPPED ov{};
		ov.InternalLow = kErrorIoPending;
		ov.InternalHigh = kStale;
		ov.dwExtendedError = kStale;
		const ULONG_PTR result = 1000 + round;
		const HRESULT extended = round % 2 ? E_FAIL : S_OK;
		const DWORD win32 = round % 2 ? kErrorFunctionFailed : ERROR_SUCCESS;
		std::atomic<bool> ready{false};
		ULONG_PTR seenHigh = 0;
		DWORD seenExtended = 0;
		std::thread watcher([&] {
			ready = true;
			while (*reinterpret_cast<volatile ULONG_PTR*>(&ov.InternalLow) == kErrorIoPending) {
			}
			seenHigh = *reinterpret_cast<volatile ULONG_PTR*>(&ov.InternalHigh);
			seenExtended = *reinterpret_cast<volatile DWORD*>(&ov.dwExtendedError);
		});
		while (!ready) {
		}
		CHECK_EQ(CompleteOverlapped(&ov, win32, result, extended), kErrorIoPending);
		watcher.join();
		CHECK_EQ(seenHigh, result);
		CHECK_EQ(seenExtended, static_cast<DWORD>(extended));
		CHECK_EQ(static_cast<DWORD>(ov.InternalLow), win32);
	}
}

void WithoutOverlappedTheResultIsReturned() {
	CHECK_EQ(CompleteOverlapped(nullptr, ERROR_SUCCESS), DWORD{ERROR_SUCCESS});
	CHECK_EQ(CompleteOverlapped(nullptr, kErrorFunctionFailed), kErrorFunctionFailed);
}

void ResultAndExtendedError() {
	XOVERLAPPED ov{};
	CompleteOverlapped(&ov, ERROR_SUCCESS, 7);
	DWORD result = 0;
	CHECK_EQ(api::XGetOverlappedResult(&ov, &result, FALSE), DWORD{ERROR_SUCCESS});
	CHECK_EQ(result, 7u);
	CHECK_EQ(api::XGetOverlappedResult(&ov, nullptr, TRUE), DWORD{ERROR_SUCCESS});
	CHECK_EQ(api::XGetOverlappedExtendedError(&ov), S_OK);

	// A failure with its own HRESULT (the storage reader wants exactly 0x8015C004), and one without.
	XOVERLAPPED storage{};
	CompleteOverlapped(&storage, kErrorFunctionFailed, 0, kXOnlineStorageFileNotFound);
	CHECK_EQ(api::XGetOverlappedExtendedError(&storage), kXOnlineStorageFileNotFound);
	CHECK_EQ(api::XGetOverlappedResult(&storage, nullptr, FALSE), kErrorFunctionFailed);
	// The game compares the exact value (C 0x7AC200); any other one aborts an accepted invite (LOBBY_HOOKS §9).
	CHECK_EQ(kXOnlineStorageFileNotFound, static_cast<HRESULT>(0x8015C004));
	XOVERLAPPED plain{};
	CompleteOverlapped(&plain, kErrorFunctionFailed);
	CHECK_EQ(api::XGetOverlappedExtendedError(&plain), HRESULT_FROM_WIN32(kErrorFunctionFailed));

	// The compat stub's synchronous answers: the game zero-fills, so an untouched struct reads as done with 0.
	XOVERLAPPED untouched{};
	CHECK_EQ(api::XGetOverlappedResult(&untouched, &result, FALSE), DWORD{ERROR_SUCCESS});
	CHECK_EQ(api::XGetOverlappedExtendedError(&untouched), S_OK);
}

void PendingOpsSomeoneElseLeft() {
	XOVERLAPPED ov{};
	ov.InternalLow = kErrorIoPending;
	CHECK_EQ(api::XGetOverlappedResult(&ov, nullptr, FALSE), kErrorIoIncomplete);
	CHECK_EQ(api::XGetOverlappedExtendedError(&ov), HRESULT_FROM_WIN32(kErrorIoIncomplete));

	// bWait blocks on the event until the op completes on another thread.
	HANDLE event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
	ov.hEvent = event;
	std::thread completer([&] {
		Sleep(20);
		CompleteOverlapped(&ov, ERROR_SUCCESS, 3);
	});
	DWORD result = 0;
	CHECK_EQ(api::XGetOverlappedResult(&ov, &result, TRUE), DWORD{ERROR_SUCCESS});
	CHECK_EQ(result, 3u);
	completer.join();
	CHECK_EQ(WaitForSingleObject(event, 0), DWORD{WAIT_OBJECT_0});
	CloseHandle(event);

	// Cancel marks a pending op; a done one keeps its result.
	XOVERLAPPED pending{};
	pending.InternalLow = kErrorIoPending;
	CHECK_EQ(api::XCancelOverlapped(&pending), DWORD{ERROR_SUCCESS});
	CHECK_EQ(static_cast<DWORD>(pending.InternalLow), kErrorCancelled);
	CHECK_EQ(api::XGetOverlappedExtendedError(&pending), HRESULT_FROM_WIN32(kErrorCancelled));
	XOVERLAPPED done{};
	CompleteOverlapped(&done, ERROR_SUCCESS, 9);
	CHECK_EQ(api::XCancelOverlapped(&done), DWORD{ERROR_SUCCESS});
	CHECK_EQ(static_cast<DWORD>(done.InternalLow), DWORD{ERROR_SUCCESS});
	CHECK_EQ(done.InternalHigh, ULONG_PTR{9});
	CHECK_EQ(api::XCancelOverlapped(nullptr), DWORD{ERROR_SUCCESS});
}

void RealOpsCompleteBeforeTheyReturn() {
	// The game's pattern (0x7B7CD0): memset the struct, call, then poll InternalLow each frame.
	HANDLE event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
	XOVERLAPPED ov{};
	ov.hEvent = event;
	HANDLE session = nullptr;
	CHECK_EQ(api::XSessionCreate(0x2F, 0, 5, 1, nullptr, nullptr, &ov, &session), kErrorIoPending);
	CHECK(!OverlappedPending(ov));
	CHECK_EQ(WaitForSingleObject(event, 0), DWORD{WAIT_OBJECT_0});
	CloseHandle(event);
	// LIVE is not available: the failure is in the struct, as the game reads it.
	DWORD result = kStale;
	CHECK_EQ(api::XGetOverlappedResult(&ov, &result, FALSE), kErrorNotLoggedOn);
	CHECK_EQ(api::XGetOverlappedExtendedError(&ov), HRESULT_FROM_WIN32(kErrorNotLoggedOn));

	// Never 996: every op is done at return, so the first poll already has the answer.
	for (int i = 0; i < 3; ++i) {
		std::memset(&ov, 0, sizeof ov);
		CHECK_EQ(api::XSessionStart(session, 0, &ov), kErrorIoPending);
		CHECK(api::XGetOverlappedResult(&ov, nullptr, FALSE) != kErrorIoIncomplete);
	}

	// The fixed failures complete through the overlapped with the HRESULT the game checks.
	std::memset(&ov, 0, sizeof ov);
	CHECK_EQ(api::XStorageDownloadToMemory(0, L"ember:/x/sftk.xoc", 0, nullptr, 0, nullptr, &ov), kErrorIoPending);
	CHECK_EQ(static_cast<DWORD>(ov.InternalLow), kErrorFunctionFailed);
	CHECK_EQ(api::XGetOverlappedExtendedError(&ov), kXOnlineStorageFileNotFound);
	std::memset(&ov, 0, sizeof ov);
	CHECK_EQ(api::XUserEstimateRankForRating(1, nullptr, 0, nullptr, &ov), kErrorIoPending);
	CHECK_EQ(api::XGetOverlappedExtendedError(&ov), E_FAIL);
	std::memset(&ov, 0, sizeof ov);
	CHECK_EQ(api::XStorageUploadFromMemory(0, L"x", 0, nullptr, &ov), kErrorIoPending);
	CHECK_EQ(api::XGetOverlappedExtendedError(&ov), S_OK);
}

} // namespace

int main() {
	InternalLowIsWrittenLast();
	WithoutOverlappedTheResultIsReturned();
	ResultAndExtendedError();
	PendingOpsSomeoneElseLeft();
	RealOpsCompleteBeforeTheyReturn();
	std::puts("SfxtXliveOverlapped: ok");
	return 0;
}
