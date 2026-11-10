// The offline ordinals Ember took over from the compat stub (package COMPAT, XLIVE_API §10b), group by group, as the
// game's callers use them (Community fc1d9604, Hex-Rays on fix11.i64):
//   - protected buffers: zeroed, the DLC flag objects' reads and writes, bounds (nothing touched out of range, S_OK),
//     a foreign pointer and a double free left alone;
//   - profile settings: the region reader's two calls (122 with the size, then the ids with a zero of their type);
//   - the offline services: the stub's answers (handles -1, sizes, nothing written where it wrote nothing, every
//     XOVERLAPPED left alone), byte order, and one log line per ordinal however often it is called.
// The save envelope (protected data) has its own test (saves_test.cxx).
#include "Api.hxx"
#include "Context.hxx"
#include "Members.hxx"
#include "Offline.hxx"
#include "PBuffer.hxx"
#include "session_peer.hxx"
#include "test_support.hxx"

#include <cstring>
#include <cwchar>
#include <vector>

using namespace xlive;

namespace {

constexpr DWORD kFill = 0xCCCCCCCC;

void BuffersStartZeroedAndKeepWhatIsWritten() {
	XLIVE_PROTECTED_BUFFER* b = nullptr;
	CHECK_EQ(api::XLivePBufferAllocate(8, &b), S_OK);   // ExpansionPurchasableFlags (C 0x7DD340)
	CHECK(b != nullptr);
	DWORD size = 0;
	CHECK(pbuffer::SizeOf(b, &size));
	CHECK_EQ(size, DWORD{8});
	BYTE all[8];
	std::memset(all, 0xCC, sizeof all);
	CHECK_EQ(api::XLivePBufferGetByteArray(b, 0, all, 8), S_OK);
	for (BYTE v : all) CHECK_EQ(v, BYTE{0});

	// The constructor's writes, then the setters' read-modify-write (C 0x7DC5D0: byte 7 |= 2; C 0x7DC620: word 5 |= 2).
	const BYTE ones[5] = {1, 1, 1, 1, 1};
	const WORD zero = 0;
	CHECK_EQ(api::XLivePBufferSetByteArray(b, 0, ones, 5), S_OK);
	CHECK_EQ(api::XLivePBufferSetByteArray(b, 5, reinterpret_cast<const BYTE*>(&zero), 2), S_OK);
	CHECK_EQ(api::XLivePBufferSetByte(b, 7, 1), S_OK);
	BYTE v = 0;
	CHECK_EQ(api::XLivePBufferGetByte(b, 7, &v), S_OK);
	CHECK_EQ(v, BYTE{1});
	CHECK_EQ(api::XLivePBufferSetByte(b, 7, static_cast<BYTE>(v | 2)), S_OK);
	WORD word = 0;
	CHECK_EQ(api::XLivePBufferGetByteArray(b, 5, reinterpret_cast<BYTE*>(&word), 2), S_OK);
	word |= 2;
	CHECK_EQ(api::XLivePBufferSetByteArray(b, 5, reinterpret_cast<const BYTE*>(&word), 2), S_OK);
	DWORD high = 0;
	CHECK_EQ(api::XLivePBufferGetDWORD(b, 4, &high), S_OK);
	CHECK_EQ(high, DWORD{0x03000201});   // bytes 4..7: 01, 02 00, 03

	// Out of range: S_OK and nothing touched (the stub let a byte through at offset == size; Ember does not).
	BYTE outside = 0x5A;
	CHECK_EQ(api::XLivePBufferGetByte(b, 8, &outside), S_OK);
	CHECK_EQ(outside, BYTE{0x5A});
	CHECK_EQ(api::XLivePBufferSetByte(b, 8, 9), S_OK);
	DWORD d = kFill;
	CHECK_EQ(api::XLivePBufferGetDWORD(b, 5, &d), S_OK);
	CHECK_EQ(d, kFill);
	CHECK_EQ(api::XLivePBufferSetDWORD(b, 0xFFFFFFFE, 1), S_OK);
	BYTE big[16];
	std::memset(big, 0x77, sizeof big);
	CHECK_EQ(api::XLivePBufferGetByteArray(b, 1, big, 8), S_OK);
	CHECK_EQ(big[0], BYTE{0x77});
	CHECK_EQ(api::XLivePBufferSetByteArray(b, 0xFFFFFFFF, big, 2), S_OK);
	CHECK_EQ(api::XLivePBufferGetByteArray(b, 0, all, 8), S_OK);
	const BYTE want[8] = {1, 1, 1, 1, 1, 2, 0, 3};
	CHECK(std::memcmp(all, want, 8) == 0);
	// Null outputs are ignored, as the stub ignored them.
	CHECK_EQ(api::XLivePBufferGetByte(b, 0, nullptr), S_OK);
	CHECK_EQ(api::XLivePBufferGetDWORD(b, 0, nullptr), S_OK);
	CHECK_EQ(api::XLivePBufferGetByteArray(b, 0, nullptr, 4), S_OK);

	// A pointer that is not a buffer, and null, are left alone; a freed buffer loses its tag.
	DWORD notABuffer[8] = {};
	auto* foreign = reinterpret_cast<XLIVE_PROTECTED_BUFFER*>(notABuffer);
	CHECK_EQ(api::XLivePBufferSetDWORD(foreign, 0, 0x11111111), S_OK);
	CHECK_EQ(notABuffer[4], DWORD{0});
	CHECK(!pbuffer::SizeOf(foreign, nullptr));
	CHECK_EQ(api::XLivePBufferFree(foreign), S_OK);
	CHECK_EQ(api::XLivePBufferFree(nullptr), S_OK);
	CHECK_EQ(api::XLivePBufferFree(b), S_OK);

	// The four flag objects and the licence, sized as the game asks: each starts zeroed.
	for (DWORD n : {DWORD{8}, DWORD{64}, DWORD{4 * 37}, DWORD{6 * 120}, DWORD{28}, DWORD{0}}) {
		XLIVE_PROTECTED_BUFFER* p = nullptr;
		CHECK_EQ(api::XLivePBufferAllocate(n, &p), S_OK);
		std::vector<BYTE> bytes(n + 1, 0xCC);
		CHECK_EQ(api::XLivePBufferGetByteArray(p, 0, bytes.data(), n), S_OK);
		for (DWORD i = 0; i < n; ++i) CHECK_EQ(bytes[i], BYTE{0});
		CHECK_EQ(bytes[n], BYTE{0xCC});
		CHECK_EQ(api::XLivePBufferFree(p), S_OK);
	}
	XLIVE_PROTECTED_BUFFER* none = reinterpret_cast<XLIVE_PROTECTED_BUFFER*>(1);
	CHECK_EQ(api::XLivePBufferAllocate(0xFFFFFFFF, &none), E_OUTOFMEMORY);
	CHECK(none == nullptr);
	CHECK_EQ(api::XLivePBufferAllocate(8, nullptr), E_POINTER);
}

void TheRegionReadsZero() {
	// C 0x7A86E0: XUserReadProfileSettings(0, 0, 1, &id, &cb = 0, NULL, NULL), malloc(cb + 16), the same with the buffer,
	// then the first setting's nData (pSettings + 32).
	const DWORD id = 0x10040005;
	DWORD cb = 0;
	CHECK_EQ(api::XUserReadProfileSettings(0, 0, 1, &id, &cb, nullptr, nullptr), DWORD{ERROR_INSUFFICIENT_BUFFER});
	CHECK_EQ(cb, DWORD{8 + 40});
	std::vector<BYTE> buffer(cb + 16, 0xCC);
	auto* results = reinterpret_cast<XUSER_READ_PROFILE_SETTING_RESULT*>(buffer.data());
	CHECK_EQ(api::XUserReadProfileSettings(0, 0, 1, &id, &cb, results, nullptr), DWORD{ERROR_SUCCESS});
	CHECK_EQ(results->dwSettingsLen, DWORD{1});
	CHECK(reinterpret_cast<BYTE*>(results->pSettings) == buffer.data() + 8);
	const XUSER_PROFILE_SETTING& s = results->pSettings[0];
	CHECK_EQ(s.source, offline::kSourceDefault);
	CHECK_EQ(s.user.dwUserIndex, DWORD{0});
	CHECK_EQ(s.dwSettingId, id);
	CHECK_EQ(s.data.type, BYTE{XUSER_DATA_TYPE_INT32});
	CHECK_EQ(*reinterpret_cast<const DWORD*>(buffer.data() + 8 + 32), DWORD{0});   // what the game reads
	CHECK_EQ(buffer[cb], BYTE{0xCC});   // nothing past the size it gave

	// Several ids, a too-small buffer, and an XOVERLAPPED (finished before the return, D11).
	const DWORD ids[3] = {0x10040005, 0x10040038, 0x20000003};
	cb = 50;
	std::vector<BYTE> more(8 + 3 * 40, 0xCC);
	auto* r3 = reinterpret_cast<XUSER_READ_PROFILE_SETTING_RESULT*>(more.data());
	CHECK_EQ(api::XUserReadProfileSettings(0, 0, 3, ids, &cb, r3, nullptr), DWORD{ERROR_INSUFFICIENT_BUFFER});
	CHECK_EQ(cb, DWORD{8 + 3 * 40});
	XOVERLAPPED ov{};
	CHECK_EQ(api::XUserReadProfileSettings(0, 1, 3, ids, &cb, r3, &ov), DWORD{ERROR_IO_PENDING});
	CHECK_EQ(api::XGetOverlappedResult(&ov, nullptr, FALSE), DWORD{ERROR_SUCCESS});
	CHECK_EQ(api::XGetOverlappedExtendedError(&ov), S_OK);
	CHECK_EQ(r3->dwSettingsLen, DWORD{3});
	CHECK_EQ(r3->pSettings[1].dwSettingId, ids[1]);
	CHECK_EQ(r3->pSettings[2].data.type, BYTE{XUSER_DATA_TYPE_INT64});
	CHECK_EQ(r3->pSettings[2].user.dwUserIndex, DWORD{1});
	CHECK_EQ(api::XUserReadProfileSettings(0, 0, 1, &id, nullptr, nullptr, nullptr), DWORD{ERROR_INVALID_PARAMETER});
}

void ProtectedDataIsACopy() {
	// The envelope's calls in detail are saves_test.cxx's; here the edges.
	HANDLE context = nullptr;
	XLIVE_PROTECTED_DATA_INFORMATION info{8, 0};
	CHECK_EQ(api::XLiveCreateProtectedDataContext(&info, &context), S_OK);
	CHECK(context == offline::ProtectedDataContext());
	CHECK_EQ(api::XLiveCreateProtectedDataContext(&info, nullptr), E_POINTER);
	const BYTE data[6] = {1, 2, 3, 4, 5, 6};
	BYTE out[6] = {};
	DWORD cb = 3;   // too small: the size, nothing copied (the stub copied past it)
	CHECK_EQ(api::XLiveProtectData(data, 6, out, &cb, context), HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER));
	CHECK_EQ(cb, DWORD{6});
	CHECK_EQ(out[0], BYTE{0});
	CHECK_EQ(api::XLiveProtectData(data, 6, out, &cb, context), S_OK);
	CHECK(std::memcmp(out, data, 6) == 0);
	CHECK_EQ(api::XLiveProtectData(data, 6, out, nullptr, context), E_POINTER);
	// Unprotect needs both out pointers (E_FAIL, as the stub), and hands the context back with any answer.
	HANDLE back = nullptr;
	CHECK_EQ(api::XLiveUnprotectData(out, 6, out, nullptr, &back), E_FAIL);
	CHECK_EQ(api::XLiveUnprotectData(out, 6, out, &cb, nullptr), E_FAIL);
	cb = 0;
	CHECK_EQ(api::XLiveUnprotectData(out, 6, nullptr, &cb, &back), HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER));
	CHECK_EQ(cb, DWORD{6});
	CHECK(back == offline::ProtectedDataContext());
	// Flags: always 0 (bit 0 with the online XUID would reject every save); a short info is not written.
	XLIVE_PROTECTED_DATA_INFORMATION query{8, 0xFFFFFFFF};
	CHECK_EQ(api::XLiveQueryProtectedDataInformation(back, &query), S_OK);
	CHECK_EQ(query.dwFlags, DWORD{0});
	XLIVE_PROTECTED_DATA_INFORMATION shortInfo{4, 0xFFFFFFFF};
	CHECK_EQ(api::XLiveQueryProtectedDataInformation(back, &shortInfo), S_OK);
	CHECK_EQ(shortInfo.dwFlags, DWORD{0xFFFFFFFF});
	CHECK_EQ(api::XLiveCloseProtectedDataContext(back), S_OK);
	CHECK_EQ(api::XLiveProtectedVerifyFile(nullptr, nullptr, L"x"), S_OK);
}

void TheServicesAreNotAvailable() {
	CHECK_EQ(api::XSocketNTOHS(0xE803), u_short{0x03E8});
	CHECK_EQ(api::XSocketHTONS(1000), u_short{0xE803});
	CHECK_EQ(api::XLiveRender(), S_OK);
	CHECK_EQ(api::XLiveOnResetDevice(nullptr), S_OK);
	CHECK_EQ(api::XLivePreTranslateMessage(nullptr), FALSE);

	void* engine = reinterpret_cast<void*>(1);
	HANDLE worker = reinterpret_cast<HANDLE>(2);
	CHECK_EQ(api::XHVCreateEngine(nullptr, &worker, &engine), offline::kNoVoiceEngine);
	CHECK(engine == nullptr);
	CHECK(worker == reinterpret_cast<HANDLE>(2));
	CHECK(FAILED(api::XHVCreateEngine(nullptr, nullptr, nullptr)));   // C 0x7A6FD0 checks < 0

	CHECK_EQ(api::XShowMessagesUI(0), DWORD{ERROR_INVALID_FUNCTION});
	CHECK_EQ(api::XShowGuideUI(0), DWORD{ERROR_INVALID_FUNCTION});
	CHECK_EQ(api::XShowFriendsUI(0), DWORD{ERROR_SUCCESS});
	CHECK_EQ(api::XShowGamerCardUI(0, 1), DWORD{ERROR_SUCCESS});
	CHECK_EQ(api::XShowSigninUI(1, 0), DWORD{ERROR_SUCCESS});
	WCHAR text[8] = L"abc";
	XOVERLAPPED ov{};
	CHECK_EQ(api::XShowKeyboardUI(0, 0, text, nullptr, nullptr, text, 8, &ov), DWORD{ERROR_SUCCESS});
	CHECK(std::wcscmp(text, L"abc") == 0);
	CHECK_EQ(ov.InternalLow, ULONG_PTR{0});

	BOOL flag = FALSE;
	XUID xuid = 1;
	CHECK_EQ(api::XUserAreUsersFriends(0, &xuid, 1, &flag, nullptr), DWORD{ERROR_SUCCESS});   // no room: no friend
	CHECK_EQ(flag, FALSE);
	CHECK_EQ(api::XUserMuteListQuery(0, xuid, &flag), DWORD{ERROR_SUCCESS});
	CHECK_EQ(flag, FALSE);

	DWORD size = kFill;
	HANDLE h = nullptr;
	CHECK_EQ(api::XFriendsCreateEnumerator(0, 0, 100, &size, &h), DWORD{ERROR_SUCCESS});
	CHECK(h == INVALID_HANDLE_VALUE);
	CHECK_EQ(size, kFill);
	DWORD items = 7;
	CHECK_EQ(api::XEnumerate(h, nullptr, 0, &items, &ov), DWORD{ERROR_NO_MORE_FILES});   // C 0x7AE7C0 wants 997
	CHECK_EQ(items, DWORD{0});

	CHECK_EQ(api::XUserWriteAchievements(1, nullptr, &ov), DWORD{ERROR_SUCCESS});
	CHECK_EQ(ov.InternalLow, ULONG_PTR{0});
	h = nullptr;
	CHECK_EQ(api::XUserCreateAchievementEnumerator(0, 0, 0, 0, 1, 50, &size, &h), DWORD{ERROR_INVALID_FUNCTION});
	CHECK_EQ(size, DWORD{0});
	CHECK(h == INVALID_HANDLE_VALUE);
	CHECK(!api::XCloseHandle(h));   // the "fail!" path closes it

	DWORD results[2] = {kFill, kFill};
	size = 0;
	CHECK_EQ(api::XUserReadStats(0, 1, &xuid, 1, nullptr, &size, nullptr, nullptr), DWORD{ERROR_SUCCESS});   // not 122
	CHECK_EQ(size, DWORD{4});
	CHECK_EQ(api::XUserReadStats(0, 1, &xuid, 1, nullptr, &size, reinterpret_cast<XUSER_STATS_READ_RESULTS*>(results), &ov),
		DWORD{ERROR_SUCCESS});
	CHECK_EQ(results[0], DWORD{0});
	CHECK_EQ(results[1], kFill);
	size = kFill;
	h = nullptr;
	CHECK_EQ(api::XUserCreateStatsEnumeratorByRank(0, 1, 10, 1, nullptr, &size, &h), DWORD{ERROR_INVALID_FUNCTION});
	CHECK_EQ(size, DWORD{0});
	CHECK(h == INVALID_HANDLE_VALUE);
	size = kFill;
	h = nullptr;
	CHECK_EQ(api::XUserCreateStatsEnumeratorByXuid(0, xuid, 10, 1, nullptr, &size, &h), DWORD{ERROR_INVALID_FUNCTION});
	CHECK_EQ(size, kFill);
	CHECK(h == INVALID_HANDLE_VALUE);

	h = nullptr;
	CHECK_EQ(api::XShowMarketplaceUI(0, 1, 2, 3), DWORD{ERROR_INVALID_FUNCTION});
	CHECK_EQ(api::XContentGetMarketplaceCounts(0, 2, 8, nullptr, &ov), DWORD{ERROR_INVALID_FUNCTION});   // not 997
	CHECK_EQ(api::XMarketplaceCreateOfferEnumerator(0, 2, 0xFFFFFFFF, 10, &size, &h), DWORD{ERROR_INVALID_FUNCTION});
	CHECK_EQ(api::XMarketplaceCreateOfferEnumeratorByOffering(0, 10, nullptr, 2, &size, &h), DWORD{ERROR_INVALID_FUNCTION});
	CHECK(h == nullptr);   // nothing written
	CHECK_EQ(ov.InternalLow, ULONG_PTR{0});
}

// BETA3: a signed-in LIVE user's friend and mute answers (C 0x7BA250, 0x7B9DB0, 0x537640: SessionHolder_XLive's
// remote players). The room's other members are friends, sync and overlapped; self, a stranger or an empty XUID is not;
// a list is friends only when every XUID is; nobody is muted, and the flag is written.
void RoomMembersAreFriends() {
	Context context;
	context.id.xuid = 0x0009EECCDE133993ull;   // the guest
	link::Seat seat;
	seat.seat = 1;
	seat.gen = 1;
	seat.ina = MemberInAddr(1, 1);
	seat.xnaddr = MemberXnAddr(1, 1, seat.roomNonce);
	context.members.OnSeat(seat);
	for (uint8_t s : {uint8_t{0}, uint8_t{1}}) {
		link::Member m;
		m.seat = s;
		m.gen = 1;
		m.up = true;
		m.ina = MemberInAddr(s, 1);
		m.xnaddr = MemberXnAddr(s, 1, seat.roomNonce);
		m.xuid = s == 0 ? 0x00090235FAA7A6F6ull : context.id.xuid;
		context.members.OnMember(m);
	}
	Context::Scope scope(context);
	const XUID host = 0x00090235FAA7A6F6ull, self = context.id.xuid, stranger = 0x0009000012345678ull;
	BOOL flag = FALSE;
	CHECK_EQ(api::XUserAreUsersFriends(0, &host, 1, &flag, nullptr), DWORD{ERROR_SUCCESS});
	CHECK_EQ(flag, TRUE);
	XOVERLAPPED ov{};
	flag = FALSE;
	CHECK_EQ(api::XUserAreUsersFriends(0, &host, 1, &flag, &ov), DWORD{ERROR_IO_PENDING});
	CHECK_EQ(flag, TRUE);
	CHECK_EQ(ov.InternalLow, ULONG_PTR{ERROR_SUCCESS});
	for (XUID x : {self, stranger, XUID{0}}) {
		flag = TRUE;
		CHECK_EQ(api::XUserAreUsersFriends(0, &x, 1, &flag, nullptr), DWORD{ERROR_SUCCESS});
		CHECK_EQ(flag, FALSE);
	}
	const XUID pair[2] = {host, stranger};
	flag = TRUE;
	CHECK_EQ(api::XUserAreUsersFriends(0, pair, 2, &flag, nullptr), DWORD{ERROR_SUCCESS});
	CHECK_EQ(flag, FALSE);
	CHECK_EQ(api::XUserAreUsersFriends(0, &host, 1, nullptr, nullptr), DWORD{ERROR_INVALID_PARAMETER});
	CHECK_EQ(api::XUserAreUsersFriends(1, &host, 1, &flag, nullptr), DWORD{ERROR_NO_SUCH_USER});
	flag = TRUE;
	CHECK_EQ(api::XUserMuteListQuery(0, host, &flag), DWORD{ERROR_SUCCESS});
	CHECK_EQ(flag, FALSE);
}
void OneLinePerOrdinal() {
	fake::FakeHub hub;
	test::Peer peer(hub, 0x00090000E2E00001ull, "host");
	peer.On([] {
		for (int i = 0; i < 5; ++i) api::XUserWriteAchievements(1, nullptr, nullptr);   // C 0x5D0C00, every frame
		api::XLiveUninitialize();
		api::XLiveUninitialize();
		return 0;
	});
	CHECK_EQ(peer.CountLines("XUserWriteAchievements count 1 -> 0 (offline, first call)"), size_t{1});
	CHECK_EQ(peer.CountLines("XLiveUninitialize -> 0 (offline, first call)"), size_t{1});
}

} // namespace

int main() {
	BuffersStartZeroedAndKeepWhatIsWritten();
	TheRegionReadsZero();
	ProtectedDataIsACopy();
	TheServicesAreNotAvailable();
	OneLinePerOrdinal();
	RoomMembersAreFriends();
	std::puts("SfxtXliveOffline: ok");
	return 0;
}
