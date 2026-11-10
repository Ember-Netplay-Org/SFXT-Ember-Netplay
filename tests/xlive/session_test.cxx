// XSession (XLIVE_API §6, I2 SessionRecord): the host's sequence from the trace on a 3-member fake hub, with the
// record every other member caches checked against the host's at each step; over-full private slots pass (D12); six
// Starts without an End; Delete withdraws the advertisement, and a deleted handle refuses further ops; host
// migration both ways; Delete without an overlapped is synchronous; and the I10 lines.
#include "session_peer.hxx"
#include "test_support.hxx"

using namespace xlive;
using xlive::fake::FakeHub;
using xlive::test::Peer;
using xlive::test::RoomRecord;
using xlive::test::SameRecord;

namespace {

constexpr uint64_t kHostXuid = 0x00090000E2E00000ull;
constexpr uint64_t kGuest1Xuid = 0x00090000E2E00001ull;
constexpr uint64_t kGuest2Xuid = 0x00090000E2E00002ull;
constexpr uint64_t kOutsiderXuid = 0x00090000E2E00009ull;   // joined by the game, never a room member here

struct Room {
	FakeHub hub;
	Peer host{hub, kHostXuid, "host"};
	Peer guest1{hub, kGuest1Xuid, "guest1"};
	Peer guest2{hub, kGuest2Xuid, "guest2"};

	Room() {
		host.Start();
		guest1.Start();
		guest2.Start();
		hub.Pump();
	}

	// Every other member's cache holds exactly what the host advertises for h.
	void CheckRoomSees(HANDLE h) {
		hub.Pump();
		std::optional<link::SessionRecord> advert = host.sessions().AdvertOf(h);
		CHECK(advert.has_value());
		for (Peer* viewer : {&guest1, &guest2}) {
			std::optional<link::SessionRecord> seen = RoomRecord(*viewer, host.Self().seat, advert->xnkid);
			CHECK(seen.has_value());
			CHECK(SameRecord(*seen, *advert));
		}
	}
};

DWORD Run(Peer& peer, const std::function<DWORD(PXOVERLAPPED)>& op) {
	return peer.On([&] {
		XOVERLAPPED ov{};
		DWORD r = op(&ov);
		CHECK_EQ(r, kErrorIoPending);
		CHECK_EQ(static_cast<DWORD>(ov.InternalLow), DWORD{ERROR_SUCCESS});
		return r;
	});
}

void HostSequence() {
	Room room;
	Peer& host = room.host;
	HANDLE h = nullptr;
	XSESSION_INFO info{};
	ULONGLONG nonce = 0;
	host.On([&] {
		test::SetHostContexts();
		return 0;
	});

	// 1. Create (0x2F, public 5, private 1): the handle and nonce are written before it returns, and the host made the
	// session's identity with its own address.
	Run(host, [&](PXOVERLAPPED ov) { return api::XSessionCreate(0x2F, 0, 5, 1, &nonce, &info, ov, &h); });
	CHECK(IsEmberHandle(h));
	CHECK(nonce != 0);
	CHECK_EQ(info.sessionID.ab[0] & 0xF0, 0x80);
	CHECK(info.hostAddress == host.Self().xnaddr);
	room.CheckRoomSees(h);
	link::SessionRecord r = *host.sessions().AdvertOf(h);
	CHECK(r.xnkid == info.sessionID);
	CHECK(std::memcmp(&r.xnkey, &info.keyExchangeKey, sizeof r.xnkey) == 0);
	CHECK_EQ(r.flags, 0x2Fu);
	CHECK_EQ(r.maxPublic, 5u);
	CHECK_EQ(r.maxPrivate, 1u);
	CHECK_EQ(r.filledPublic + r.filledPrivate, 0u);
	CHECK_EQ(r.contexts.size(), size_t{3});   // the user's contexts at the time
	CHECK_EQ(r.properties.size(), size_t{1});
	CHECK_EQ(r.properties[0].type, BYTE{XUSER_DATA_TYPE_INT32});   // typed by the id's top nibble

	// 2. JoinLocal(user 0, private).
	const DWORD user0 = 0;
	const BOOL isPrivate = TRUE;
	Run(host, [&](PXOVERLAPPED ov) { return api::XSessionJoinLocal(h, 1, &user0, &isPrivate, ov); });
	room.CheckRoomSees(h);
	CHECK_EQ(host.sessions().AdvertOf(h)->filledPrivate, 1u);

	// 3. Modify with the same flags and slots.
	Run(host, [&](PXOVERLAPPED ov) { return api::XSessionModify(h, 0x2F, 5, 1, ov); });
	room.CheckRoomSees(h);

	// 4. JoinRemote x3, all private: the private pool is over-full and nothing fails (D12).
	for (XUID xuid : {kGuest1Xuid, kGuest2Xuid, kOutsiderXuid}) {
		Run(host, [&](PXOVERLAPPED ov) { return api::XSessionJoinRemote(h, 1, &xuid, &isPrivate, ov); });
		room.CheckRoomSees(h);
	}
	r = *host.sessions().AdvertOf(h);
	CHECK_EQ(r.filledPrivate, 4u);
	CHECK_EQ(r.filledPublic, 0u);
	// The same XUID again changes its slot, not the count.
	const BOOL isPublic = FALSE;
	Run(host, [&](PXOVERLAPPED ov) { return api::XSessionJoinRemote(h, 1, &kOutsiderXuid, &isPublic, ov); });
	r = *host.sessions().AdvertOf(h);
	CHECK_EQ(r.filledPrivate, 3u);
	CHECK_EQ(r.filledPublic, 1u);

	// 5. Start six times without an End (the trace's six battles on one handle).
	for (uint32_t n = 1; n <= 6; ++n) {
		Run(host, [&](PXOVERLAPPED ov) { return api::XSessionStart(h, 0, ov); });
		room.CheckRoomSees(h);
		CHECK_EQ(host.sessions().AdvertOf(h)->startCount, n);
		// After a battle the game modifies with the same flags, then starts again.
		Run(host, [&](PXOVERLAPPED ov) { return api::XSessionModify(h, 0x2F, 5, 1, ov); });
	}
	CHECK(host.sessions().SessionOf(h)->started);

	// 6. LeaveRemote: one known XUID and one never joined (not an error).
	const XUID leaving[2] = {kGuest2Xuid, 0x00090000DEADBEEFull};
	Run(host, [&](PXOVERLAPPED ov) { return api::XSessionLeaveRemote(h, 2, leaving, ov); });
	room.CheckRoomSees(h);
	CHECK_EQ(host.sessions().AdvertOf(h)->filledPrivate, 2u);

	// 7. End, then 8. Delete: the advertisement goes from every member and from the hub.
	Run(host, [&](PXOVERLAPPED ov) { return api::XSessionEnd(h, ov); });
	room.CheckRoomSees(h);
	CHECK(!host.sessions().SessionOf(h)->started);
	CHECK_EQ(room.hub.SessionCount(), size_t{1});
	Run(host, [&](PXOVERLAPPED ov) { return api::XSessionDelete(h, ov); });
	room.hub.Pump();
	CHECK_EQ(room.hub.SessionCount(), size_t{0});
	CHECK(room.guest1.sessions().RoomSessions().empty());
	CHECK(room.guest2.sessions().RoomSessions().empty());
	CHECK(!host.sessions().AdvertOf(h));

	// A deleted session refuses ops (without touching the overlapped) until the game closes the handle.
	host.On([&] {
		XOVERLAPPED ov{};
		ov.InternalLow = 0x5A5A;
		CHECK_EQ(api::XSessionStart(h, 0, &ov), DWORD{ERROR_INVALID_HANDLE});
		CHECK_EQ(api::XSessionDelete(h, &ov), DWORD{ERROR_INVALID_HANDLE});
		CHECK_EQ(static_cast<DWORD>(ov.InternalLow), 0x5A5Au);
		CHECK(api::XCloseHandle(h));
		CHECK(!api::XCloseHandle(h));
		CHECK_EQ(api::XSessionModify(h, 0x2F, 5, 1, &ov), DWORD{ERROR_INVALID_HANDLE});
		return 0;
	});

	// The I10 lines the e2e flows wait on.
	CHECK(host.HasLine("xlive: XSessionCreate flags 0x0000002f public 5 private 1 host 1 -> 997"));
	CHECK(host.HasLine("xlive: XSessionModify flags 0x0000002f public 5 private 1 -> 997"));
	CHECK_EQ(host.CountLines("xlive: XSessionJoinRemote count 1 -> 997"), size_t{4});
	CHECK_EQ(host.CountLines("xlive: XSessionStart -> 997"), size_t{6});
	CHECK(host.HasLine("xlive: XSessionEnd -> 997"));
}

void GuestJoinsAndCloseWithdraws() {
	Room room;
	HANDLE hostSession = nullptr;
	XSESSION_INFO info{};
	Run(room.host, [&](PXOVERLAPPED ov) { return api::XSessionCreate(0x2F, 0, 5, 1, nullptr, &info, ov, &hostSession); });
	room.hub.Pump();

	// The guest's join form (0x7B8A60): flags 0x2E and the search result's XSESSION_INFO as input. It is not advertised.
	XSESSION_INFO joined = info;
	HANDLE guestSession = nullptr;
	ULONGLONG nonce = 0;
	Run(room.guest1, [&](PXOVERLAPPED ov) { return api::XSessionCreate(0x2E, 0, 2, 0, &nonce, &joined, ov, &guestSession); });
	CHECK(std::memcmp(&joined, &info, sizeof info) == 0);   // pInfo is input for a joiner
	CHECK(nonce != 0);
	CHECK(!room.guest1.sessions().AdvertOf(guestSession));
	room.hub.Pump();
	CHECK_EQ(room.hub.SessionCount(), size_t{1});
	const DWORD user0 = 0;
	Run(room.guest1, [&](PXOVERLAPPED ov) { return api::XSessionJoinLocal(guestSession, 1, &user0, nullptr, ov); });
	CHECK_EQ(room.guest1.sessions().SessionOf(guestSession)->members.size(), size_t{1});
	CHECK(room.guest1.HasLine("XSessionCreate flags 0x0000002e public 2 private 0 host 0 -> 997"));

	// Closing a host session that was never deleted still withdraws it.
	room.host.On([&] { return api::XCloseHandle(hostSession); });
	room.hub.Pump();
	CHECK_EQ(room.hub.SessionCount(), size_t{0});
	CHECK(room.guest2.sessions().RoomSessions().empty());
}

void MigrateBothWays() {
	Room room;
	HANDLE hostSession = nullptr;
	XSESSION_INFO hostInfo{};
	Run(room.host, [&](PXOVERLAPPED ov) { return api::XSessionCreate(0x2F, 0, 5, 1, nullptr, &hostInfo, ov, &hostSession); });
	XSESSION_INFO joined = hostInfo;
	HANDLE guestSession = nullptr;
	Run(room.guest1, [&](PXOVERLAPPED ov) { return api::XSessionCreate(0x2E, 0, 2, 0, nullptr, &joined, ov, &guestSession); });
	room.hub.Pump();

	// Local: guest 1 becomes the host. A new XNKID with its own address, written to pInfo for its MigrateRequest, and
	// its session is now advertised from its seat.
	XSESSION_INFO migrated{};
	Run(room.guest1, [&](PXOVERLAPPED ov) { return api::XSessionMigrateHost(guestSession, 0, &migrated, ov); });
	CHECK(migrated.sessionID != hostInfo.sessionID);
	CHECK_EQ(migrated.sessionID.ab[0] & 0xF0, 0x80);
	CHECK(migrated.hostAddress == room.guest1.Self().xnaddr);
	std::optional<LocalSession> now = room.guest1.sessions().SessionOf(guestSession);
	CHECK(now->host && (now->flags & kSessionHost));
	room.hub.Pump();
	std::optional<link::SessionRecord> seen = RoomRecord(room.guest2, room.guest1.Self().seat, migrated.sessionID);
	CHECK(seen.has_value());
	CHECK(SameRecord(*seen, *room.guest1.sessions().AdvertOf(guestSession)));

	// Remote: the old host follows (user 254 = XUSER_INDEX_NONE, pInfo = the new host's). Its advertisement goes.
	XSESSION_INFO follow = migrated;
	Run(room.host, [&](PXOVERLAPPED ov) { return api::XSessionMigrateHost(hostSession, kUserIndexNone, &follow, ov); });
	now = room.host.sessions().SessionOf(hostSession);
	CHECK(!now->host && !(now->flags & kSessionHost));
	CHECK(std::memcmp(&now->info, &migrated, sizeof migrated) == 0);
	CHECK(!room.host.sessions().AdvertOf(hostSession));
	room.hub.Pump();
	CHECK(!RoomRecord(room.guest2, room.host.Self().seat, hostInfo.sessionID));
	CHECK_EQ(room.hub.SessionCount(), size_t{1});   // only the new host's

	// A user index that is neither local nor NONE is refused.
	room.host.On([&] {
		XOVERLAPPED ov{};
		CHECK_EQ(api::XSessionMigrateHost(hostSession, 9, &follow, &ov), DWORD{ERROR_INVALID_PARAMETER});
		return 0;
	});
}

void DeleteWithoutOverlappedIsSynchronous() {
	Room room;
	room.host.On([&] {
		XSESSION_INFO info{};
		HANDLE h = nullptr;
		// The shutdown path (byte_11C781C): no overlapped anywhere, every answer is the result.
		CHECK_EQ(api::XSessionCreate(0x2F, 0, 5, 1, nullptr, &info, nullptr, &h), DWORD{ERROR_SUCCESS});
		CHECK(xlive::CurrentSessions()->LastCreated() == h);
		CHECK_EQ(api::XSessionStart(h, 0, nullptr), DWORD{ERROR_SUCCESS});
		CHECK_EQ(api::XSessionDelete(h, nullptr), DWORD{ERROR_SUCCESS});
		CHECK(api::XCloseHandle(h));
		// Bad arguments are refused before anything happens, and a refused Create is not the last one created.
		CHECK_EQ(api::XSessionCreate(0x2F, 0, 5, 1, nullptr, nullptr, nullptr, &h), DWORD{ERROR_INVALID_PARAMETER});
		CHECK(xlive::CurrentSessions()->LastCreated() == h);
		CHECK_EQ(api::XSessionJoinRemote(reinterpret_cast<HANDLE>(0x1234), 0, nullptr, nullptr, nullptr),
			DWORD{ERROR_INVALID_HANDLE});
		// Stats are not kept, but the op completes.
		CHECK_EQ(api::XSessionWriteStats(h, kHostXuid, 0, nullptr, nullptr), DWORD{ERROR_SUCCESS});
		return 0;
	});
	room.hub.Pump();
	CHECK_EQ(room.hub.SessionCount(), size_t{0});
	// Before XLiveInitializeEx there is no module.
	XSESSION_INFO info{};
	HANDLE h = nullptr;
	CHECK_EQ(api::XSessionCreate(0x2F, 0, 5, 1, nullptr, &info, nullptr, &h), kErrorNotInitialised);
}

void ArbitrationTwoCalls() {
	Room room;
	room.host.On([&] {
		XSESSION_INFO info{};
		HANDLE h = nullptr;
		api::XSessionCreate(0x73F, 0, 5, 1, nullptr, &info, nullptr, &h);
		const XUID members[2] = {kHostXuid, kGuest1Xuid};
		api::XSessionJoinRemote(h, 2, members, nullptr, nullptr);
		DWORD cb = 0;
		CHECK_EQ(api::XSessionArbitrationRegister(h, 0, 1, &cb, nullptr, nullptr), kErrorInsufficientBuffer);
		CHECK(cb >= sizeof(XSESSION_REGISTRATION_RESULTS) + 2 * (sizeof(XSESSION_REGISTRANT) + sizeof(XUID)));
		std::vector<uint8_t> buffer(cb);
		auto* results = reinterpret_cast<XSESSION_REGISTRATION_RESULTS*>(buffer.data());
		XOVERLAPPED ov{};
		CHECK_EQ(api::XSessionArbitrationRegister(h, 0, 1, &cb, results, &ov), kErrorIoPending);
		CHECK_EQ(results->wNumRegistrants, 2u);
		for (DWORD i = 0; i < 2; ++i) {
			const XSESSION_REGISTRANT& r = results->rgRegistrants[i];
			CHECK_EQ(r.bNumUsers, 1u);
			CHECK_EQ(r.rgUsers[0], members[i]);
			const uint8_t* p = reinterpret_cast<const uint8_t*>(r.rgUsers);
			CHECK(p >= buffer.data() && p + sizeof(XUID) <= buffer.data() + buffer.size());
		}
		return 0;
	});
}

} // namespace

int main() {
	HostSequence();
	GuestJoinsAndCloseWithdraws();
	MigrateBothWays();
	DeleteWithoutOverlappedIsSynchronous();
	ArbitrationTwoCalls();
	std::puts("SfxtXliveSession: ok");
	return 0;
}
