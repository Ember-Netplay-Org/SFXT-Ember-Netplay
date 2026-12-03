// The Games for Windows LIVE types SFTK.exe passes to xlive.dll, laid out as the game reads them
// (docs/design/online/XLIVE_API.md §2), and the codes and flags Ember's offline answers use.
// The structs keep their GFWL names and sit at global scope, as in the SDK's xlive.h, so Api.hxx reads
// like the real export list. Sizes are asserted: a wrong one corrupts the game's memory, not ours. Only the structs
// xlive reads or writes are complete; the ones it merely passes along are opaque (the end of the list), so no code can
// start depending on a layout nobody verified.
// Every value below comes from the game's own reads (Hex-Rays on Steam 662b50cd, cited in XLIVE_API.md) or the GFWL
// SDK where the game only passes it through. Addresses name their build: Steam is SFTK.exe 662b50cd; C is the
// Community Fix v1.1 port.
#pragma once

#include <winsock2.h>
#include <windows.h>

#include <cstddef>
#include <cstdint>

static_assert(sizeof(void*) == 4, "xlive is 32-bit: SFTK.exe is a 32-bit game, and these layouts hold 32-bit pointers");

typedef ULONGLONG XUID;

struct XNADDR {
	IN_ADDR ina;
	IN_ADDR inaOnline;
	WORD wPortOnline;
	BYTE abEnet[6];
	BYTE abOnline[20];
};
static_assert(sizeof(XNADDR) == 36, "XNADDR is 0x24 B: the game keeps an XNKID right after it");

// Passed by value (XSessionSearchByID): two stack slots.
struct XNKID {
	BYTE ab[8];
};
static_assert(sizeof(XNKID) == 8, "XNKID");

// XUSER_DATA's type byte; the union holds the value.
enum : BYTE {
	XUSER_DATA_TYPE_CONTEXT = 0,
	XUSER_DATA_TYPE_INT32 = 1,
	XUSER_DATA_TYPE_INT64 = 2,
	XUSER_DATA_TYPE_DOUBLE = 3,
	XUSER_DATA_TYPE_UNICODE = 4,
	XUSER_DATA_TYPE_FLOAT = 5,
	XUSER_DATA_TYPE_BINARY = 6,
	XUSER_DATA_TYPE_DATETIME = 7,
	XUSER_DATA_TYPE_NULL = 0xFF,
};

struct XUSER_DATA {
	BYTE type;
	union {
		LONG nData;
		LONGLONG i64Data;
		double dblData;
		struct {
			DWORD cbData;
			LPWSTR pwszData;
		} string;
		float fData;
		struct {
			DWORD cbData;
			BYTE* pbData;
		} binary;
		FILETIME ftData;
	};
};
static_assert(sizeof(XUSER_DATA) == 16 && offsetof(XUSER_DATA, nData) == 8, "XUSER_DATA: union at +8");

struct XOVERLAPPED {
	ULONG_PTR InternalLow;       // the Win32 result; 997 while pending; written last (XLIVE_API §3)
	ULONG_PTR InternalHigh;      // result or byte count
	ULONG_PTR InternalContext;
	HANDLE hEvent;
	void* pCompletionRoutine;
	DWORD_PTR dwCompletionContext;
	DWORD dwExtendedError;       // HRESULT, 0 on success
};
static_assert(sizeof(XOVERLAPPED) == 28, "the game memsets its XOVERLAPPED as 28 B");
typedef XOVERLAPPED* PXOVERLAPPED;

struct XUSER_SIGNIN_INFO {
	XUID xuid;
	DWORD dwInfoFlags;
	DWORD UserSigninState;
	DWORD dwGuestNumber;
	DWORD dwSponsorUserIndex;
	CHAR szUserName[16];
};
static_assert(sizeof(XUSER_SIGNIN_INFO) == 40, "the sign-in manager copies 0x28 B");

// Content packages (XLIVE_API §10a). The game's DLC loader (CsSys::DownloadContentsWin32, Community vtable 0xE4AE78)
// fills the retrieval info at C 0x5CED59 and reads 32-byte items back from XEnumerate (C 0x5CEEA0).
constexpr size_t kContentIdSize = 20;
struct XLIVE_CONTENT_INFO {
	DWORD dwContentAPIVersion;   // 1
	DWORD dwTitleID;             // the loader skips an item whose title is 0
	DWORD dwContentType;         // 2: a DLC package (content.xbx ContentPackageType)
	BYTE abContentID[kContentIdSize];
};
static_assert(sizeof(XLIVE_CONTENT_INFO) == 32, "XLIVE_CONTENT_INFO: the loader steps its items by 32 bytes");

struct XLIVE_CONTENT_RETRIEVAL_INFO {
	DWORD dwContentAPIVersion;   // +0x00: 1
	DWORD dwRetrievalMask;       // +0x04: 2 (XLLN logged it as "mask 0x2" next to "type 0x2")
	DWORD dwUserIndex;           // +0x08
	DWORD dwReserved;            // +0x0C (guess: the XUID's alignment; the game leaves it 0)
	XUID xuidUser;               // +0x10 (guess; 0 from the game)
	DWORD dwTitleID;             // +0x18 (guess; 0 from the game, XLLN took its own title)
	DWORD dwContentType;         // +0x1C: 2, the game's only content type
	BYTE abReserved[0x18];       // the game zero-fills 0x38 bytes
};
static_assert(sizeof(XLIVE_CONTENT_RETRIEVAL_INFO) == 0x38, "XLIVE_CONTENT_RETRIEVAL_INFO");

// XLivePBufferAllocate's buffer (PBuffer.hxx): opaque to the game, which only passes it back to the PBuffer ordinals.
struct XLIVE_PROTECTED_BUFFER;

// Protected data (XLIVE_API §10b). The game's save envelope (C 0x5CBDE0 writes, C 0x5CBEE0 reads) asks for a context
// with this info (cbSize 8, flags 0) and later reads the flags back: bit 0 set with a nonzero online XUID rejects the
// save, so Ember always answers 0.
struct XLIVE_PROTECTED_DATA_INFORMATION {
	DWORD cbSize;
	DWORD dwFlags;
};
static_assert(sizeof(XLIVE_PROTECTED_DATA_INFORMATION) == 8, "the save envelope passes cbSize 8 (C 0x5CBDE0, C 0x5CBEE0)");

// XUserReadProfileSettings (5331). The region reader (C 0x7A86E0) asks for one setting and reads the first setting's
// nData at pSettings + 32.
struct XUSER_PROFILE_SETTING {
	DWORD source;          // XSOURCE_*
	union {
		DWORD dwUserIndex;
		XUID xuid;
	} user;                // +0x08
	DWORD dwSettingId;     // +0x10
	XUSER_DATA data;       // +0x18: type, then the value at +0x20
};
static_assert(sizeof(XUSER_PROFILE_SETTING) == 40 && offsetof(XUSER_PROFILE_SETTING, data.nData) == 32,
	"XUSER_PROFILE_SETTING: the region reader takes nData at +32 (C 0x7A86E0)");

struct XUSER_READ_PROFILE_SETTING_RESULT {
	DWORD dwSettingsLen;               // the number of settings
	XUSER_PROFILE_SETTING* pSettings;
};
static_assert(sizeof(XUSER_READ_PROFILE_SETTING_RESULT) == 8, "XUSER_READ_PROFILE_SETTING_RESULT");

// Passed through by calls Ember answers with a fixed result and never reads (XLIVE_API §10 "S", and every ordinal of
// ApiNotAvailable.cxx): opaque on purpose.
struct XLIVE_INITIALIZE_INFO;
struct XHV_INIT_PARAMS;
struct XUSER_ACHIEVEMENT;
struct XUSER_STATS_SPEC;
struct XUSER_STATS_READ_RESULTS;
struct XOFFERING_CONTENTAVAILABLE_RESULT;
struct XUSER_RANK_REQUEST;
struct XUSER_ESTIMATE_RANK_RESULTS;
struct XSTORAGE_DOWNLOAD_TO_MEMORY_RESULTS;
struct MESSAGEBOX_RESULT;
struct XNetStartupParams;
struct XNKEY;
struct XNQOS;
struct XSESSION_INFO;
struct XSESSION_SEARCHRESULT_HEADER;
struct XSESSION_REGISTRATION_RESULTS;
struct XSESSION_VIEW_PROPERTIES;
struct XUSER_CONTEXT;
struct XUSER_PROPERTY;
struct XINVITE_INFO;
struct FIND_USER_INFO;
struct FIND_USERS_RESPONSE;
typedef DWORD XSTORAGE_FACILITY;

namespace xlive {

// SFxT's title, as the content packages are keyed (Content.cxx: the folder of a package is its title id).
constexpr DWORD kTitleId = 0x43430FA5;
// The offline XUID for user 0, ((user + 1) * 0x10001000) in both dwords, as the compat stub that Ember replaced
// answered it. Saves live under it (savedata\1000100010001000, SAVES.md).
constexpr XUID kOfflineXuid = 0x1000100010001000ull;

// Ember's tagged handles (notification listeners). Content handles are kernel objects (Content.hxx); every other handle
// the game passes (the -1 of an offline enumerator it was refused) is no live object (XLIVE_API §1.4).
constexpr DWORD kHandleTag = 0xE3000000;
constexpr DWORD kHandleTagMask = 0xFF000000;

// Win32 codes the overlapped and two-call protocols use (winerror.h has the values; named here as the spec uses them).
constexpr DWORD kErrorIoPending = ERROR_IO_PENDING;              // 997
constexpr DWORD kErrorIoIncomplete = ERROR_IO_INCOMPLETE;        // 996
constexpr DWORD kErrorInsufficientBuffer = ERROR_INSUFFICIENT_BUFFER;   // 122
constexpr DWORD kErrorCancelled = ERROR_CANCELLED;               // 1223
constexpr DWORD kErrorFunctionFailed = ERROR_FUNCTION_FAILED;    // 1627
// What every LIVE service answers while LIVE is unavailable (ApiNotAvailable.cxx), and what a user that is not signed
// in (users 1..3) is told.
constexpr DWORD kErrorNotLoggedOn = ERROR_NOT_LOGGED_ON;         // 1245
// The storage reader expects exactly this when a file is missing (Steam 0x7ACA70, Community 0x7AC200: ADDRESSES.md
// `x.storage`, bytes and Hex-Rays); XLLN failed the same way.
constexpr HRESULT kXOnlineStorageFileNotFound = static_cast<HRESULT>(0x8015C004);

// Sign-in (XLIVE_API §4).
constexpr DWORD kMaxLocalUsers = 4;        // XUSER_MAX_COUNT; only user 0 signs in
constexpr DWORD kSigninNotSignedIn = 0;
constexpr DWORD kSigninToLive = 2;
constexpr DWORD kSigninInfoOnlineXuidOnly = 1;
constexpr DWORD kSigninInfoOfflineXuidOnly = 2;
constexpr DWORD kUserInfoLiveEnabled = 1;
constexpr DWORD kPrivilegeMultiplayerSessions = 254;
constexpr DWORD kPrivilegeCommunications = 252;
constexpr DWORD kPrivilegeCommunicationsFriendsOnly = 251;
constexpr size_t kMaxUserName = 15;        // gamertag characters; the game passes cch 16

// Notifications (XLIVE_API §5). A notification's area is bits 25..30 of its id; a listener names areas as a mask.
constexpr ULONGLONG kNotifySystem = 0x01;
constexpr ULONGLONG kNotifyLive = 0x02;
constexpr ULONGLONG NotifyAreaOf(DWORD id) { return 1ull << ((id >> 25) & 0x3F); }
constexpr DWORD kNotifySigninChanged = 0x0000000A;
constexpr DWORD kNotifyLiveConnectionChanged = 0x02000001;
static_assert(NotifyAreaOf(kNotifySigninChanged) == kNotifySystem && NotifyAreaOf(kNotifyLiveConnectionChanged) == kNotifyLive,
	"notification areas");

// XNet (XLIVE_API §7): what XNetGetTitleXnAddr and XNetGetEthernetLinkStatus say. The game only tests them for nonzero
// (C 0x7C5270): 0 is PENDING and makes it ask again every tick.
constexpr DWORD kXnAddrEthernet = 0x02;
constexpr DWORD kXnAddrStatic = 0x04;
constexpr DWORD kXnAddrGateway = 0x20;
constexpr DWORD kXnAddrDns = 0x40;
constexpr DWORD kTitleXnAddrFlags = kXnAddrEthernet | kXnAddrStatic | kXnAddrGateway | kXnAddrDns;
constexpr DWORD kEthernetLinkStatus = 0x01 | 0x02 | 0x08;   // active, 100 Mbps, full duplex
constexpr DWORD kConnectLost = 3;          // XNET_CONNECT_STATUS_LOST: ends the game's connect at once

} // namespace xlive
