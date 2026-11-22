// The Games for Windows LIVE types SFTK.exe passes to xlive.dll, laid out as the game reads them
// (docs/design/online/XLIVE_API.md §2), and the codes and flags Ember's answers use (§3-§8).
// The structs keep their GFWL names and sit at global scope, as in the SDK's xlive.h, so Api.hxx reads
// like the real export list. Sizes are asserted: a wrong one corrupts the game's memory, not ours.
// Every value below comes from the game's own reads (Hex-Rays on Steam 662b50cd, cited in XLIVE_API.md),
// the XLLN host log, or the GFWL SDK where the game only passes it through.
// Addresses name their build: Steam is SFTK.exe 662b50cd; C is the Community Fix v1.1 port, given only where
// TRANSPORT.md §6 lists one (masked byte-window matches, §1.2).
#pragma once

#include <winsock2.h>
#include <windows.h>

#include <cstddef>
#include <cstdint>
#include <cstring>

static_assert(sizeof(void*) == 4, "xlive is 32-bit: SFTK.exe is a 32-bit game, and these layouts hold 32-bit pointers");

typedef ULONGLONG XUID;

struct XNADDR {
	IN_ADDR ina;          // the member's address on the room (I1: 00 00 g s+1)
	IN_ADDR inaOnline;    // the same (Ember has no NAT side)
	WORD wPortOnline;     // htons(1000)
	BYTE abEnet[6];       // 'E' 'M' 00 00 g s
	BYTE abOnline[20];    // roomNonce[8] s g 'S' 'F' 'X' 'T' 00 x6
};
static_assert(sizeof(XNADDR) == 36, "XNADDR is 0x24 B: connect code keeps an XNKID right after it");

struct XNKID {
	BYTE ab[8];
};
static_assert(sizeof(XNKID) == 8, "XNKID");

struct XNKEY {
	BYTE ab[16];
};
static_assert(sizeof(XNKEY) == 16, "XNKEY");

struct XSESSION_INFO {
	XNKID sessionID;
	XNADDR hostAddress;
	XNKEY keyExchangeKey;
};
static_assert(sizeof(XSESSION_INFO) == 60, "session code copies XSESSION_INFO as 0x3C B");

struct XUSER_CONTEXT {
	DWORD dwContextId;
	DWORD dwValue;
};
static_assert(sizeof(XUSER_CONTEXT) == 8, "the game builds search contexts with an 8 B stride");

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

struct XUSER_PROPERTY {
	DWORD dwPropertyId;
	XUSER_DATA value;
};
static_assert(sizeof(XUSER_PROPERTY) == 24 && offsetof(XUSER_PROPERTY, value) == 8,
	"XUSER_PROPERTY: 24 B stride, type at +8, value at +16 (Steam 0x7BE6D0 / C 0x7BDE70)");

struct XSESSION_SEARCHRESULT {
	XSESSION_INFO info;            // +0x00
	DWORD dwOpenPublicSlots;       // +0x3C
	DWORD dwOpenPrivateSlots;      // +0x40
	DWORD dwFilledPublicSlots;     // +0x44
	DWORD dwFilledPrivateSlots;    // +0x48
	DWORD cProperties;             // +0x4C
	DWORD cContexts;               // +0x50
	XUSER_PROPERTY* pProperties;   // +0x54
	XUSER_CONTEXT* pContexts;      // +0x58
};
static_assert(sizeof(XSESSION_SEARCHRESULT) == 92, "the session finder steps results by 92 B (Steam 0x7BE3A0)");

struct XSESSION_SEARCHRESULT_HEADER {
	DWORD dwSearchResults;
	XSESSION_SEARCHRESULT* pResults;
};
static_assert(sizeof(XSESSION_SEARCHRESULT_HEADER) == 8, "XSESSION_SEARCHRESULT_HEADER");

struct XNQOSINFO {
	BYTE bFlags;
	BYTE bReserved;
	WORD cProbesXmit;
	WORD cProbesRecv;
	WORD cbData;
	BYTE* pbData;
	WORD wRttMinInMsecs;
	WORD wRttMedInMsecs;
	DWORD dwUpBitsPerSec;
	DWORD dwDnBitsPerSec;
};
static_assert(sizeof(XNQOSINFO) == 24, "XNQOSINFO");

struct XNQOS {
	UINT cxnqos;
	UINT cxnqosPending;
	XNQOSINFO axnqosinfo[1];   // cxnqos entries: allocate 8 + 24n bytes
};
static_assert(offsetof(XNQOS, axnqosinfo) == 8 && offsetof(XNQOS, axnqosinfo[0].pbData) == 16 &&
	offsetof(XNQOS, axnqosinfo[0].wRttMedInMsecs) == 22,
	"the QoS read (Steam 0x7BDF50 / C 0x7BD6F0): bFlags +8, pbData +16, wRttMed +22");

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

// XLIVE_API §2 lists it as 84 B: that is where the data ends. Natural packing rounds the struct to 88 because of the
// XUIDs; the game reads fields only, so the offsets are what must hold.
struct XINVITE_INFO {
	XUID xuidInvitee;
	XUID xuidInviter;
	DWORD dwTitleID;
	XSESSION_INFO hostInfo;
	BOOL fFromGameInvite;
};
static_assert(offsetof(XINVITE_INFO, hostInfo) == 20 && offsetof(XINVITE_INFO, fFromGameInvite) == 80, "XINVITE_INFO");

// XNetStartup's parameters: 13 bytes, all BYTE (the game passes cfgSizeOfStruct = 13).
struct XNetStartupParams {
	BYTE cfgSizeOfStruct;
	BYTE cfgFlags;
	BYTE cfgSockMaxDgramSockets;
	BYTE cfgSockMaxStreamSockets;
	BYTE cfgSockDefaultRecvBufsizeInK;
	BYTE cfgSockDefaultSendBufsizeInK;
	BYTE cfgKeyRegMax;
	BYTE cfgSecRegMax;
	BYTE cfgQosDataLimitDiv4;
	BYTE cfgQosProbeTimeoutInSeconds;
	BYTE cfgQosProbeRetries;
	BYTE cfgQosSrvMaxSimultaneousResponses;
	BYTE cfgQosPairWaitTimeInSeconds;
};
static_assert(sizeof(XNetStartupParams) == 13, "XNetStartupParams");

struct XSESSION_VIEW_PROPERTIES {
	DWORD dwViewId;
	DWORD dwNumProperties;
	XUSER_PROPERTY* pProperties;
};
static_assert(sizeof(XSESSION_VIEW_PROPERTIES) == 12, "XSESSION_VIEW_PROPERTIES");

struct XSESSION_REGISTRANT {
	ULONGLONG qwMachineID;
	DWORD bTrustworthiness;
	DWORD bNumUsers;
	XUID* rgUsers;
};
static_assert(sizeof(XSESSION_REGISTRANT) == 24, "XSESSION_REGISTRANT");

struct XSESSION_REGISTRATION_RESULTS {
	DWORD wNumRegistrants;
	XSESSION_REGISTRANT* rgRegistrants;
};
static_assert(sizeof(XSESSION_REGISTRATION_RESULTS) == 8, "XSESSION_REGISTRATION_RESULTS");

// Content packages (XLIVE_API §10a, package AUDIO). The game's DLC loader (CsSys::DownloadContentsWin32, Community
// vtable 0xE4AE78) fills the retrieval info at C 0x5CED59 and reads 32-byte items back from XEnumerate (C 0x5CEEA0).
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

// Protected data (XLIVE_API §10b, package COMPAT). The game's save envelope (C 0x5CBDE0 writes, C 0x5CBEE0 reads) asks
// for a context with this info (cbSize 8, flags 0) and later reads the flags back: bit 0 set with a nonzero online XUID
// rejects the save, so Ember always answers 0.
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

// XUserFindUsers (5377), as the game's gamertag cache uses it (replay names, research 2026-11-22): the driver
// (C 0x7A7AB0) asks with up to 100 {xuid, name} entries; the poll (C 0x7A7E90) reads the count at +0 and the entry
// pointer at +4, entries of 24 bytes with the name at +8, and keeps those with a nonzero XUID and a non-empty name.
struct FIND_USER_INFO {
	XUID qwUserId;
	CHAR szGamerTag[16];
};
static_assert(sizeof(FIND_USER_INFO) == 24 && offsetof(FIND_USER_INFO, szGamerTag) == 8, "the poll's 24-byte entry");
struct FIND_USERS_RESPONSE {
	DWORD dwResults;
	FIND_USER_INFO* pUsers;
};
static_assert(sizeof(void*) != 4 || (sizeof(FIND_USERS_RESPONSE) == 8 && offsetof(FIND_USERS_RESPONSE, pUsers) == 4),
	"the poll reads the count at +0 and the pointer at +4");

// Passed through by calls Ember answers with a fixed result and never reads (XLIVE_API §10 "S"): opaque on purpose,
// so no code can start depending on a layout nobody verified.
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
typedef DWORD XSTORAGE_FACILITY;

inline bool operator==(const XNADDR& a, const XNADDR& b) { return std::memcmp(&a, &b, sizeof a) == 0; }
inline bool operator!=(const XNADDR& a, const XNADDR& b) { return !(a == b); }
inline bool operator==(const XNKID& a, const XNKID& b) { return std::memcmp(&a, &b, sizeof a) == 0; }
inline bool operator!=(const XNKID& a, const XNKID& b) { return !(a == b); }

namespace xlive {

// SFxT's title, as XINVITE_INFO.dwTitleID must carry it (Steam 0x5D0CA0 checks it).
constexpr DWORD kTitleId = 0x43430FA5;
// The offline XUID for user 0, ((user + 1) * 0x10001000) in both dwords, as the compat stub that Ember replaced
// answered it. Saves live under it (savedata\1000100010001000, SAVES.md).
constexpr XUID kOfflineXuid = 0x1000100010001000ull;

// Ember's tagged handles (sessions, listeners). Content handles are kernel objects (Content.hxx); every other handle
// the game passes (the -1 of an offline enumerator it was refused) is no live object (XLIVE_API §1.4).
constexpr DWORD kHandleTag = 0xE3000000;
constexpr DWORD kHandleTagMask = 0xFF000000;

// Win32 codes the overlapped and two-call protocols use (winerror.h has the values; named here as the spec uses them).
constexpr DWORD kErrorIoPending = ERROR_IO_PENDING;              // 997
constexpr DWORD kErrorIoIncomplete = ERROR_IO_INCOMPLETE;        // 996
constexpr DWORD kErrorInsufficientBuffer = ERROR_INSUFFICIENT_BUFFER;   // 122
constexpr DWORD kErrorCancelled = ERROR_CANCELLED;               // 1223
constexpr DWORD kErrorFunctionFailed = ERROR_FUNCTION_FAILED;    // 1627
// The storage reader expects exactly this when a file is missing (Steam 0x7ACA70, Community 0x7AC200: ADDRESSES.md
// `x.storage`, bytes and Hex-Rays); XLLN failed the same way.
constexpr HRESULT kXOnlineStorageFileNotFound = static_cast<HRESULT>(0x8015C004);

// Sign-in (XLIVE_API §4).
constexpr DWORD kSigninNotSignedIn = 0;
constexpr DWORD kSigninLocally = 1;
constexpr DWORD kSigninToLive = 2;
constexpr DWORD kSigninInfoOnlineXuidOnly = 1;
constexpr DWORD kSigninInfoOfflineXuidOnly = 2;
constexpr DWORD kUserInfoLiveEnabled = 1;
constexpr DWORD kUserInfoGuest = 2;        // never set: the game treats a guest bit change as a user change
constexpr DWORD kUserIndexNone = 254;      // XSessionMigrateHost: "another member is the new host"
constexpr DWORD kUserIndexAny = 255;
constexpr DWORD kPrivilegeMultiplayerSessions = 254;
constexpr DWORD kPrivilegeCommunications = 252;
constexpr DWORD kPrivilegeCommunicationsFriendsOnly = 251;
constexpr size_t kMaxUserName = 15;        // gamertag characters; the game passes cch 16

// Contexts and properties the lobby reads (XLIVE_API §1.7, §4).
constexpr DWORD kContextPresence = 0x8001;
constexpr DWORD kContextGameType = 0x800A;
constexpr DWORD kContextGameMode = 0x800B;
constexpr DWORD kPropertyVersion = 0x10000001;     // atol of the build string: 444020209 on both builds
constexpr DWORD kPropertyGamerPuid = 0x20008007;   // host XUID, int64: real LIVE adds it to every result
constexpr DWORD kPropertyGamerHostname = 0x40008109;   // host name, UTF-16: likewise

// Notifications (XLIVE_API §5). A notification's area is bits 25..30 of its id; a listener names areas as a mask.
constexpr ULONGLONG kNotifySystem = 0x01;
constexpr ULONGLONG kNotifyLive = 0x02;
constexpr ULONGLONG kNotifyFriends = 0x04;
constexpr ULONGLONG kNotifyCustom = 0x08;
constexpr ULONGLONG kNotifyXmp = 0x20;
constexpr ULONGLONG kNotifyMsgr = 0x40;
constexpr ULONGLONG kNotifyParty = 0x80;
constexpr ULONGLONG NotifyAreaOf(DWORD id) { return 1ull << ((id >> 25) & 0x3F); }
constexpr DWORD kNotifySysUi = 0x00000009;
constexpr DWORD kNotifySigninChanged = 0x0000000A;
constexpr DWORD kNotifyStorageDevicesChanged = 0x0000000B;
constexpr DWORD kNotifyMuteListChanged = 0x00000011;
constexpr DWORD kNotifyLiveConnectionChanged = 0x02000001;
constexpr DWORD kNotifyLiveInviteAccepted = 0x02000002;
constexpr DWORD kNotifyFriendAdded = 0x04000002;
constexpr DWORD kNotifyFriendRemoved = 0x04000003;
static_assert(NotifyAreaOf(kNotifySigninChanged) == kNotifySystem && NotifyAreaOf(kNotifyLiveInviteAccepted) == kNotifyLive &&
	NotifyAreaOf(kNotifyFriendAdded) == kNotifyFriends, "notification areas");

// XSession flags (XLIVE_API §6): standard host 0x2F, ranked 0x73F, partner 0x2B.
constexpr DWORD kSessionHost = 0x001;
constexpr DWORD kSessionUsesPresence = 0x002;
constexpr DWORD kSessionUsesStats = 0x004;
constexpr DWORD kSessionUsesMatchmaking = 0x008;
constexpr DWORD kSessionUsesArbitration = 0x010;
constexpr DWORD kSessionUsesPeerNetwork = 0x020;
constexpr DWORD kSessionJoinViaPresenceDisabled = 0x100;
constexpr DWORD kSessionInvitesDisabled = 0x200;
constexpr DWORD kSessionJoinInProgressDisabled = 0x400;
constexpr DWORD kSessionHiddenMask = kSessionJoinViaPresenceDisabled | kSessionInvitesDisabled;   // 0x300 closes a room

// XNet (XLIVE_API §7).
constexpr DWORD kXnAddrPending = 0x00;     // stalls the comm setup until a seat arrives
constexpr DWORD kXnAddrNone = 0x01;
constexpr DWORD kXnAddrEthernet = 0x02;
constexpr DWORD kXnAddrStatic = 0x04;
constexpr DWORD kXnAddrDhcp = 0x08;
constexpr DWORD kXnAddrGateway = 0x20;
constexpr DWORD kXnAddrDns = 0x40;
constexpr DWORD kXnAddrOnline = 0x80;
constexpr DWORD kConnectIdle = 0;
constexpr DWORD kConnectPending = 1;
constexpr DWORD kConnectConnected = 2;
constexpr DWORD kConnectLost = 3;
constexpr DWORD kEthernetActive = 0x01;
constexpr DWORD kEthernet100Mbps = 0x02;
constexpr DWORD kEthernetFullDuplex = 0x08;
constexpr DWORD kQosListenEnable = 0x01;
constexpr DWORD kQosListenDisable = 0x02;
constexpr DWORD kQosListenSetData = 0x04;
constexpr DWORD kQosListenSetBitsPerSec = 0x08;
constexpr DWORD kQosListenRelease = 0x10;
constexpr BYTE kQosComplete = 0x01;
constexpr BYTE kQosTargetContacted = 0x02;
constexpr BYTE kQosTargetDisabled = 0x04;
constexpr BYTE kQosDataReceived = 0x08;
constexpr UINT kQosMaxLookups = 10;        // the game never asks for more than 10 addresses at once
constexpr WORD kQosRttUnknown = 0xFFFF;

// XSockets (XLIVE_API §8, TRANSPORT §1.3): the protocol triples and the game's fixed ports.
constexpr int kIpprotoVdp = 254;           // VDP = (AF_INET, SOCK_DGRAM, 254); UDP = (AF_INET, SOCK_DGRAM, 17)
constexpr WORD kPortGame = 1000;           // VDP battle stream and the TCP lobby listener
constexpr WORD kPortBroadcast = 1001;      // UDP, SO_BROADCAST
constexpr WORD kPortPing = 1002;           // VDP QoS ping (a blocking socket)

} // namespace xlive
