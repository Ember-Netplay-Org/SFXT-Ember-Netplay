// XC1's module of one xlive Context: the signed-in user's contexts and properties, notification listeners, the
// sessions this xlive opened, the room's advertised sessions as the bridge relays them, and QoS (XLIVE_API §4-§7).
//
// A host session is advertised to the room: every change to it (create, join, leave, modify, start, end, QoS listen,
// migrate) sends the whole SessionRecord again as SESSION_PUT, and Delete sends SESSION_DEL (I2). The record takes the
// user's contexts and properties as they are at each of those calls (XLIVE_API open question 5): XUserSetContext and
// XUserSetProperty alone do not republish it, so a search sees the values of the host's last session call, as real
// LIVE captures them at session calls. Republishing on a set waits on the RX1 host trace (GUEST_TRACE U2). Search and
// QoS answer from the cached SESSION records and MEMBER rtts (D11).
//
// Locking: the game's threads call in, the transport's thread delivers events. One lock guards the module's state; it
// is never held while calling the transport or the log, and Members has its own.
//
// Open points (for M1/M2): a search hides only 0x300-closed sessions; LIVE's guessed "started with
// JOIN_IN_PROGRESS_DISABLED (0x400)" rule needs a started bit the frozen SessionRecord does not carry. A host whose
// link comes back with a new seat keeps its old sessions unadvertised (the bridge dropped them with the old seat) and
// their hostAddress stale; the game sees its peers drop and tears the session down, so nothing re-advertises them.
#pragma once

#include "Context.hxx"
#include "Handles.hxx"
#include "NameBook.hxx"
#include "Notify.hxx"

#include <array>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <string>
#include <thread>
#include <vector>

namespace xlive {

constexpr DWORD kMaxLocalUsers = 4;                          // XUSER_MAX_COUNT; only user 0 signs in
// Every API call before XLiveInitializeEx built the Context and this module.
constexpr DWORD kErrorNotInitialised = ERROR_SERVICE_NOT_ACTIVE;
constexpr DWORD kErrorNotSignedIn = ERROR_NOT_LOGGED_ON;      // users 1..3
constexpr DWORD kMaxSearchResults = 25;                       // the game asks for min(2n, 25) (TRANSPORT §6)
// The room host's seat (I1: its bridge seats its own xlive first). A guest in an Ember room searches for its session.
constexpr uint8_t kRoomHostSeat = 0;
// How long a guest's search waits for the room host's SESSION record before it answers what it has (XLIVE_API §6.2).
constexpr DWORD kRoomHostWaitMs = 10000;
// XInviteGetAcceptedInfo with no accepted invite: what the compat stub returned (XLIVE_API §4).
constexpr DWORD kNoAcceptedInvite = ERROR_INVALID_FUNCTION;   // 1
// An X property id names its XUSER_DATA type in its top nibble (0x1... int32, 0x2... int64, 0x4... UTF-16).
constexpr unsigned kPropertyTypeShift = 28;
constexpr BYTE PropertyTypeOf(DWORD propertyId) { return static_cast<BYTE>(propertyId >> kPropertyTypeShift); }
// The XNKID kind the host writes into ab[0]: 0x80 = an online peer session; the low nibble is random (I1).
constexpr BYTE kXnkidOnlinePeer = 0x80;
constexpr BYTE kXnkidRandomMask = 0x0F;

struct SessionMember {
	XUID xuid = 0;
	bool privateSlot = false;
};

// A session this xlive created (host or joined), as the handle sees it.
struct LocalSession {
	DWORD userIndex = 0;
	DWORD flags = 0;
	DWORD maxPublic = 0;
	DWORD maxPrivate = 0;
	XSESSION_INFO info{};
	ULONGLONG nonce = 0;
	bool host = false;
	bool deleted = false;      // XSessionDelete ran; the handle lives until XCloseHandle
	bool started = false;
	uint32_t startCount = 0;   // XSessionStart calls on this handle; the game starts again without an End
	bool qosEnabled = false;
	DWORD qosBitsPerSec = 0;
	std::vector<uint8_t> qosData;
	std::vector<SessionMember> members;
};

// XUserSetContext and XUserSetProperty, per local user.
struct UserData {
	std::vector<link::SessionContext> contexts;
	std::vector<link::SessionProperty> properties;
};

// A session another member advertises, from its SESSION frames.
struct RemoteSession {
	uint8_t hostSeat = 0;
	link::SessionRecord record;
};

// XSessionSearchEx (or SearchByID when id is set): what to match and how many to return.
struct SearchQuery {
	DWORD numResults = 0;
	std::vector<link::SessionContext> contexts;
	std::vector<link::SessionProperty> properties;
	std::optional<XNKID> id;
};

// One search result before it is laid out in the game's buffer.
struct SearchResultView {
	XSESSION_INFO info{};
	DWORD openPublic = 0;
	DWORD openPrivate = 0;
	DWORD filledPublic = 0;
	DWORD filledPrivate = 0;
	std::vector<link::SessionContext> contexts;
	std::vector<link::SessionProperty> properties;
};

// XUSER_DATA <-> the LE value bytes a SessionProperty carries (I2).
link::SessionProperty PropertyFromUserData(DWORD propertyId, const XUSER_DATA& data);
link::SessionProperty PropertyFromBytes(DWORD propertyId, DWORD cbValue, const void* pvValue);

// The calls the game makes every frame log only when their answer changes (I10's "one line per call" would otherwise
// be a line per frame); one slot per call and user.
enum class PollKey : uint8_t {
	SigninState,
	SigninInfo,
	Xuid,
	Name,
	Privilege,
};

struct SessionModule : ITransportListener {
public:
	explicit SessionModule(Context& context);
	~SessionModule() override;

	Context& context() const { return context_; }
	Log& log() const { return context_.log; }
	// True the first time a polled call gives this value for this user, and whenever it changes.
	bool PollChanged(PollKey key, DWORD user, uint64_t value);

	// --- users (XLIVE_API §4); true when the stored value changed ---
	bool SetContext(DWORD user, DWORD id, DWORD value);
	bool SetProperty(DWORD user, const link::SessionProperty& property);
	UserData UserDataOf(DWORD user) const;

	// --- listeners and handles (§5) ---
	HANDLE CreateListener(ULONGLONG areas);
	bool NotifyNext(HANDLE listener, DWORD filter, DWORD* id, ULONG_PTR* param);
	void Notify(DWORD id, ULONG_PTR param) { notifications_.Post(id, param); }
	bool Owns(HANDLE h) const { return handles_.KindOf(h).has_value(); }
	// Frees an Ember handle; a session not yet deleted is deleted first (its advertisement goes). False if not open.
	bool Close(HANDLE h);

	// --- sessions (§6); each returns the Win32 result, ERROR_INVALID_HANDLE for a closed or deleted handle ---
	DWORD Create(DWORD flags, DWORD user, DWORD maxPublic, DWORD maxPrivate, ULONGLONG* nonce, XSESSION_INFO* info,
		HANDLE* handle);
	DWORD JoinLocal(HANDLE h, DWORD count, const DWORD* users, const BOOL* privateSlots);
	DWORD JoinRemote(HANDLE h, DWORD count, const XUID* xuids, const BOOL* privateSlots);
	DWORD LeaveLocal(HANDLE h, DWORD count, const DWORD* users);
	DWORD LeaveRemote(HANDLE h, DWORD count, const XUID* xuids);
	DWORD Modify(HANDLE h, DWORD flags, DWORD maxPublic, DWORD maxPrivate);
	DWORD Start(HANDLE h);
	DWORD End(HANDLE h);
	DWORD Delete(HANDLE h);
	DWORD MigrateHost(HANDLE h, DWORD user, XSESSION_INFO* info);
	// The members' XUIDs, for the arbitration answer; empty for a closed handle.
	std::vector<XUID> MemberXuids(HANDLE h) const;

	// --- search (Search.cxx) ---
	// The two-call protocol: 122 with the worst-case size in *cb when results is null or *cb is short; otherwise the
	// results are laid out in the caller's buffer, *count says how many, and the result is 0.
	DWORD Search(const SearchQuery& query, DWORD* cb, XSESSION_SEARCHRESULT_HEADER* results, DWORD* count) const;
	// The search the API makes (XSessionSearchEx/ByID): Search, except that a guest in an Ember room (seated, not the room
	// host) whose cache has no session of the room host yet waits for one, at most RoomHostWaitMs: with an overlapped the
	// call returns 997 pending and completes when the host's record comes (or the wait is over), without one it blocks.
	// what names the call for the log; every answer is logged, a 0 with its reason.
	DWORD SearchForGame(const SearchQuery& query, DWORD* cb, XSESSION_SEARCHRESULT_HEADER* results, PXOVERLAPPED ov,
		const std::string& what);
	// XCancelOverlapped (5254) on a search still waiting for the room host: its waiter neither lays results into the
	// caller's buffer nor completes ov. The game memsets and reissues the same XOVERLAPPED after a cancel (XLIVE_API
	// §3), so a late completion would finish the next op on it. True when a waiting search was cancelled.
	bool CancelSearch(PXOVERLAPPED ov);
	// Tests shorten the room host wait.
	void SetRoomHostWaitMs(DWORD ms) { roomHostWaitMs_ = ms; }
	// Why a search found nothing, from the cache now (for the log): every cached record and why it was left out.
	std::string NoResultReason(const SearchQuery& query) const;

	// --- the room host's invite (Invite.cxx, XLIVE_API §9.1; HOOKS) ---
	// EmberNet_AcceptRoomInvite: a guest seated in an Ember room accepts an invite to the room host's session (the
	// newest seat-0 record cached, an open one first). It is kept for XInviteGetAcceptedInfo and
	// XN_LIVE_INVITE_ACCEPTED (param 0, user 0) is posted, so the game's own invite handler joins it.
	enum class InviteResult { Posted, NoSeat, RoomHost, NoHostSession };
	InviteResult AcceptRoomInvite();
	// XInviteGetAcceptedInfo: the accepted invite for user 0 (ERROR_SUCCESS), else kNoAcceptedInvite. The invite stays
	// until the next accept, the host's SESSION_DEL of that session, or a new seat or link.
	DWORD AcceptedInvite(DWORD user, XINVITE_INFO* out) const;

	// --- QoS (Qos.cxx) ---
	// False when no open host session has this XNKID.
	bool QosListen(const XNKID& xnkid, const BYTE* data, UINT size, DWORD bitsPerSec, DWORD flags);
	// Allocates an XNQOS that is complete at return (cxnqosPending 0); free it with QosRelease.
	INT QosLookup(UINT count, const XNADDR* const* addresses, const XNKID* const* ids, XNQOS** out) const;
	static INT QosRelease(XNQOS* qos);

	// --- for tests and the log ---
	std::optional<LocalSession> SessionOf(HANDLE h) const;
	// The handle the last successful Create handed out (it may since be closed), null before one: the session
	// EmberNet_SessionStarts counts.
	HANDLE LastCreated() const;
	// What the room sees of a host session (the last SESSION_PUT), nothing for a joined or deleted one.
	std::optional<link::SessionRecord> AdvertOf(HANDLE h) const;
	std::vector<RemoteSession> RoomSessions() const;

	// The players this PC has met, for XUserFindUsers (NameBook.hxx): fed by every member with a name.
	NameBook& names() { return names_; }

	// ITransportListener: the room's advertisements, and the members' names for the book.
	void OnMember(const link::Member& member) override;
	void OnSeat(const link::Seat&) override;
	void OnLinkDown() override;
	void OnSession(uint8_t hostSeat, const link::SessionRecord& record) override;
	void OnSessionDel(uint8_t hostSeat, const XNKID& xnkid) override;

private:
	// What a change to a session must tell the room, sent after the lock is released.
	struct Advert {
		std::optional<XNKID> del;
		std::optional<link::SessionRecord> put;
	};
	// A search with an overlapped that waits for the room host; CancelSearch marks it cancelled.
	struct PendingSearch {
		PXOVERLAPPED ov = nullptr;
		bool cancelled = false;
	};

	// Runs op on a live (not deleted) session under the lock, then advertises the outcome.
	DWORD Mutate(HANDLE h, const std::function<DWORD(LocalSession&)>& op);
	// The open host session advertised under this XNKID (QoS listens are keyed by it), or null.
	HANDLE HostHandleOf(const XNKID& xnkid) const;
	LocalSession* FindLive(HANDLE h);
	Advert AdvertFor(const LocalSession& session, bool wasHost, const XNKID& previousId) const;
	void Publish(const Advert& advert);
	link::SessionRecord RecordOf(const LocalSession& session) const;
	void NewHostKeys(XSESSION_INFO& info);
	XNADDR SelfXnAddr() const;
	XUID LocalXuid(DWORD user) const;
	std::vector<SearchResultView> Matches(const SearchQuery& query) const;
	// A guest in an Ember room whose cache has no session of the room host (the search waits for one).
	bool AwaitsRoomHost() const;
	bool HasRoomHostSession() const;   // with lock_ held
	const RemoteSession* FindRemote(uint8_t hostSeat, const XNKID* xnkid) const;

	Context& context_;
	NameBook names_;
	HandleTable handles_;
	Notifications notifications_;

	mutable std::mutex lock_;
	std::array<UserData, kMaxLocalUsers> users_;
	std::map<HANDLE, LocalSession> sessions_;
	HANDLE lastCreated_ = nullptr;
	std::vector<RemoteSession> room_;
	std::optional<XINVITE_INFO> invite_;   // AcceptRoomInvite's, until replaced or stale
	// Signalled whenever room_ changes (and when the module goes): a guest's search waits on it for the room host.
	std::condition_variable roomChanged_;
	bool stopping_ = false;
	std::vector<std::thread> waiters_;
	// Guards pendingSearches_ and each entry's cancelled flag, and is held while a waiter lays its results into the
	// caller's buffer and completes ov: a cancel comes either first (nothing is written) or after (the op is done).
	// Taken before lock_ (Search takes lock_), never while lock_ is held, and never held while calling the log.
	std::mutex searchLock_;
	std::vector<std::shared_ptr<PendingSearch>> pendingSearches_;
	DWORD roomHostWaitMs_ = kRoomHostWaitMs;
	std::mt19937_64 random_;
	std::map<std::pair<PollKey, DWORD>, uint64_t> polled_;
};

// The calling thread's module (Context::Current()->sessions), or null before XLiveInitializeEx.
SessionModule* CurrentSessions();

} // namespace xlive
