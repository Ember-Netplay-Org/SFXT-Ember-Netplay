// XSessionSearchEx and XSessionSearchByID (XLIVE_API §3, §6; D10): a guest finds the room's host sessions on the fake
// hub; results step by 92 B and carry the host's info, slots, contexts and properties plus 0x20008007 (XUID) and
// 0x40008109 (name), all inside the caller's buffer; GAME_TYPE, GAME_MODE and the version filter; a closed (0x300)
// session is hidden; the size call answers 122 synchronously with at least what the second call needs. A guest in an
// Ember room whose cache has no session of the room host yet waits for it (pending, at most the room host wait), the
// filters still apply to it, and the room host or a client outside a room answers at once (XLIVE_API §6.2).
#include "Overlapped.hxx"
#include "session_peer.hxx"
#include "test_support.hxx"

#include <chrono>
#include <thread>

using namespace xlive;
using xlive::fake::FakeHub;
using xlive::test::Peer;

namespace {

constexpr DWORD kProcEndless = 3;   // the proc index is logged, not used to filter (XLIVE_API open question 1)

struct Room {
	FakeHub hub;
	Peer host{hub, 0x00090000E2E00000ull, "host"};
	Peer guest{hub, 0x00090000E2E00001ull, "guest"};
	Peer host2{hub, 0x00090000E2E00002ull, "second host"};
	HANDLE session = nullptr;
	XSESSION_INFO info{};
	HANDLE session2 = nullptr;
	XSESSION_INFO info2{};

	Room() {
		host.Start();
		guest.Start();
		host2.Start();
		hub.Pump();
		host.On([&] {
			test::SetHostContexts();
			api::XSessionCreate(0x2F, 0, 5, 1, nullptr, &info, nullptr, &session);
			const DWORD user0 = 0;
			const BOOL isPrivate = TRUE;
			api::XSessionJoinLocal(session, 1, &user0, &isPrivate, nullptr);
			return 0;
		});
		host2.On([&] {
			test::SetHostContexts();
			api::XSessionCreate(0x2F, 0, 3, 0, nullptr, &info2, nullptr, &session2);
			return 0;
		});
		hub.Pump();
	}
};

// The game's query (0x7BE6D0): GAME_TYPE and GAME_MODE contexts and the version property.
struct Query {
	XUSER_CONTEXT contexts[3] = {{kContextGameType, 0}, {kContextGameMode, 1}, {5, 1234}};
	XUSER_PROPERTY properties[1] = {};
	Query() {
		properties[0].dwPropertyId = kPropertyVersion;
		properties[0].value.type = XUSER_DATA_TYPE_INT32;
		properties[0].value.nData = static_cast<LONG>(test::kVersion);
	}
};

struct Answer {
	DWORD sizeCall = 0;
	DWORD cb = 0;
	DWORD ret = 0;
	std::vector<uint8_t> buffer;
	XSESSION_SEARCHRESULT_HEADER* header() { return reinterpret_cast<XSESSION_SEARCHRESULT_HEADER*>(buffer.data()); }
	bool Inside(const void* p, size_t size) const {
		const uint8_t* b = static_cast<const uint8_t*>(p);
		return b >= buffer.data() && b + size <= buffer.data() + buffer.size();
	}
};

// Both calls, as the session finder makes them: size first (no overlapped is touched), then the zeroed buffer.
Answer Search(Peer& peer, Query& q, DWORD numResults = 10) {
	return peer.On([&] {
		Answer a;
		XOVERLAPPED ov{};
		ov.InternalLow = 0x5A5A;
		a.sizeCall = api::XSessionSearchEx(kProcEndless, 0, numResults, 1, 1, 3, q.properties, q.contexts, &a.cb, nullptr, &ov);
		CHECK_EQ(a.sizeCall, kErrorInsufficientBuffer);
		CHECK(a.cb > 0);
		CHECK_EQ(static_cast<DWORD>(ov.InternalLow), 0x5A5Au);
		a.buffer.assign(a.cb, 0);
		std::memset(&ov, 0, sizeof ov);
		a.ret = api::XSessionSearchEx(kProcEndless, 0, numResults, 1, 1, 3, q.properties, q.contexts, &a.cb, a.header(), &ov);
		CHECK_EQ(a.ret, kErrorIoPending);
		CHECK_EQ(static_cast<DWORD>(ov.InternalLow), DWORD{ERROR_SUCCESS});
		CHECK_EQ(api::XGetOverlappedExtendedError(&ov), S_OK);   // the finder fails on any nonzero value
		return a;
	});
}

const XSESSION_SEARCHRESULT* FindResult(Answer& a, const XNKID& id) {
	for (DWORD i = 0; i < a.header()->dwSearchResults; ++i) {
		// The finder walks results by 92 B (0x7BE3A0), not by the struct.
		auto* r = reinterpret_cast<const XSESSION_SEARCHRESULT*>(reinterpret_cast<const uint8_t*>(a.header()->pResults) + 92 * i);
		if (r->info.sessionID == id) return r;
	}
	return nullptr;
}

const XUSER_PROPERTY* FindProperty(const XSESSION_SEARCHRESULT& r, DWORD id) {
	for (DWORD i = 0; i < r.cProperties; ++i) {
		if (r.pProperties[i].dwPropertyId == id) return &r.pProperties[i];
	}
	return nullptr;
}

void GuestFindsTheHosts() {
	Room room;
	Query q;
	Answer a = Search(room.guest, q);
	CHECK_EQ(a.header()->dwSearchResults, 2u);
	CHECK(a.Inside(a.header()->pResults, 2 * sizeof(XSESSION_SEARCHRESULT)));

	const XSESSION_SEARCHRESULT* r = FindResult(a, room.info.sessionID);
	CHECK(r != nullptr);
	CHECK(r->info.hostAddress == room.host.Self().xnaddr);
	// BETA4: the host address a guest dials is the host's one XNADDR (its identity, what its XNetGetTitleXnAddr gives
	// from boot, address_test), and the guest's own record of the host member holds the same bytes.
	CHECK(r->info.hostAddress == IdentityXnAddr(0x00090000E2E00000ull));
	CHECK(room.guest.context.members.BySeat(room.host.Self().seat)->xnaddr == r->info.hostAddress);
	CHECK(std::memcmp(&r->info, &room.info, sizeof room.info) == 0);   // exactly what the host's create wrote
	CHECK_EQ(r->dwOpenPublicSlots, 5u);
	CHECK_EQ(r->dwOpenPrivateSlots, 0u);   // the host's own user took the private one
	CHECK_EQ(r->dwFilledPublicSlots, 0u);
	CHECK_EQ(r->dwFilledPrivateSlots, 1u);

	// The host's contexts, inside the buffer.
	CHECK_EQ(r->cContexts, 3u);
	CHECK(a.Inside(r->pContexts, r->cContexts * sizeof(XUSER_CONTEXT)));
	CHECK_EQ(r->pContexts[0].dwContextId, kContextGameType);
	CHECK_EQ(r->pContexts[1].dwValue, 1u);
	CHECK_EQ(r->pContexts[2].dwValue, 99u);

	// The host's version, then the two LIVE adds.
	CHECK(a.Inside(r->pProperties, r->cProperties * sizeof(XUSER_PROPERTY)));
	const XUSER_PROPERTY* version = FindProperty(*r, kPropertyVersion);
	CHECK(version && version->value.type == XUSER_DATA_TYPE_INT32 && version->value.nData == static_cast<LONG>(test::kVersion));
	const XUSER_PROPERTY* puid = FindProperty(*r, kPropertyGamerPuid);
	CHECK(puid && puid->value.type == XUSER_DATA_TYPE_INT64);
	CHECK_EQ(static_cast<uint64_t>(puid->value.i64Data), room.host.context.id.xuid);
	const XUSER_PROPERTY* name = FindProperty(*r, kPropertyGamerHostname);
	CHECK(name && name->value.type == XUSER_DATA_TYPE_UNICODE);
	CHECK(a.Inside(name->value.string.pwszData, name->value.string.cbData));
	CHECK_EQ(name->value.string.cbData, DWORD{(4 + 1) * sizeof(wchar_t)});   // "host" and its NUL
	CHECK(std::wstring(name->value.string.pwszData) == L"host");

	const XSESSION_SEARCHRESULT* second = FindResult(a, room.info2.sessionID);
	CHECK(second != nullptr);
	CHECK_EQ(second->dwOpenPublicSlots, 3u);
	const XUSER_PROPERTY* name2 = FindProperty(*second, kPropertyGamerHostname);
	CHECK(std::wstring(name2->value.string.pwszData) == L"second host");

	// The size call covers what the second needed: the last byte used is inside it.
	const uint8_t* end = reinterpret_cast<const uint8_t*>(name2->value.string.pwszData) + name2->value.string.cbData;
	CHECK(end <= a.buffer.data() + a.cb);
	CHECK(room.guest.HasLine("xlive: XSessionSearchEx proc 3 results 0 -> 122"));
	CHECK(room.guest.HasLine("xlive: XSessionSearchEx proc 3 results 2 -> 997"));

	// The host does not find its own session.
	Answer own = Search(room.host, q);
	CHECK_EQ(own.header()->dwSearchResults, 1u);
	CHECK(FindResult(own, room.info2.sessionID));

	// dwNumResults caps the answer.
	Answer one = Search(room.guest, q, 1);
	CHECK_EQ(one.header()->dwSearchResults, 1u);
}

void FiltersAndHidden() {
	Room room;
	Query q;
	q.contexts[1].dwValue = 2;   // Scramble instead of Endless
	CHECK_EQ(Search(room.guest, q).header()->dwSearchResults, 0u);
	Query ranked;
	ranked.contexts[0].dwValue = 1;
	CHECK_EQ(Search(room.guest, ranked).header()->dwSearchResults, 0u);
	Query otherBuild;
	otherBuild.properties[0].value.nData = 1;
	CHECK_EQ(Search(room.guest, otherBuild).header()->dwSearchResults, 0u);
	Query ignored;
	ignored.contexts[2].dwValue = 777;   // a context outside the filter does not matter
	CHECK_EQ(Search(room.guest, ignored).header()->dwSearchResults, 2u);

	// The room is closed by toggling 0x300 (0x7B0AA0): hidden, then back.
	room.host.On([&] { return api::XSessionModify(room.session, 0x2F | kSessionHiddenMask, 5, 1, nullptr); });
	room.hub.Pump();
	Query open;
	Answer closed = Search(room.guest, open);
	CHECK_EQ(closed.header()->dwSearchResults, 1u);
	CHECK(!FindResult(closed, room.info.sessionID));
	room.host.On([&] { return api::XSessionModify(room.session, 0x2F, 5, 1, nullptr); });
	room.hub.Pump();
	CHECK_EQ(Search(room.guest, open).header()->dwSearchResults, 2u);

	// A host that leaves takes its result with it.
	room.host2.bridge.BreakLink();
	room.hub.Pump();
	CHECK_EQ(Search(room.guest, open).header()->dwSearchResults, 1u);
}

void SearchById() {
	Room room;
	room.guest.On([&] {
		DWORD cb = 0;
		CHECK_EQ(api::XSessionSearchByID(room.info.sessionID, 0, &cb, nullptr, nullptr), kErrorInsufficientBuffer);
		CHECK(cb > 0);
		std::vector<uint8_t> buffer(cb);
		auto* header = reinterpret_cast<XSESSION_SEARCHRESULT_HEADER*>(buffer.data());
		XOVERLAPPED ov{};
		CHECK_EQ(api::XSessionSearchByID(room.info.sessionID, 0, &cb, header, &ov), kErrorIoPending);
		CHECK_EQ(header->dwSearchResults, 1u);
		CHECK(header->pResults[0].info.sessionID == room.info.sessionID);
		CHECK(header->pResults[0].info.hostAddress == room.host.Self().xnaddr);

		XNKID unknown{};
		unknown.ab[0] = 0x81;
		std::memset(buffer.data(), 0, buffer.size());
		CHECK_EQ(api::XSessionSearchByID(unknown, 0, &cb, header, nullptr), DWORD{ERROR_SUCCESS});
		CHECK_EQ(header->dwSearchResults, 0u);
		CHECK(header->pResults == nullptr);
		return 0;
	});
}

void ShortBufferTakesWholeResults() {
	Room room;
	room.guest.On([&] {
		Query q;
		DWORD cb = 0;
		api::XSessionSearchEx(kProcEndless, 0, 10, 1, 1, 3, q.properties, q.contexts, &cb, nullptr, nullptr);
		std::vector<uint8_t> buffer(cb);
		auto* header = reinterpret_cast<XSESSION_SEARCHRESULT_HEADER*>(buffer.data());
		// Room for the header and one result's array entry only: no result fits whole, so none is written.
		DWORD tight = static_cast<DWORD>(sizeof *header + sizeof(XSESSION_SEARCHRESULT));
		CHECK_EQ(api::XSessionSearchEx(kProcEndless, 0, 10, 1, 1, 3, q.properties, q.contexts, &tight, header, nullptr),
			DWORD{ERROR_SUCCESS});
		CHECK_EQ(header->dwSearchResults, 0u);
		// Below the header the second call is a size call again.
		DWORD tiny = 4;
		CHECK_EQ(api::XSessionSearchEx(kProcEndless, 0, 10, 1, 1, 3, q.properties, q.contexts, &tiny, header, nullptr),
			kErrorInsufficientBuffer);
		CHECK(tiny >= cb);
		CHECK_EQ(api::XSessionSearchEx(kProcEndless, 0, 10, 1, 1, 3, q.properties, q.contexts, nullptr, header, nullptr),
			DWORD{ERROR_INVALID_PARAMETER});
		return 0;
	});
}

} // namespace

// XLIVE_API §6.2: a guest in an Ember room whose cache has no session of the room host (seat 0) yet waits for it.
struct EarlyRoom {
	FakeHub hub;
	Peer host{hub, 0x00090000E2E00000ull, "host"};   // seat 0: the room host
	Peer guest{hub, 0x00090000E2E00001ull, "guest"};
	HANDLE session = nullptr;
	XSESSION_INFO info{};
	EarlyRoom() {
		host.Start();
		guest.Start();
		hub.Pump();
	}
	void HostCreates(DWORD gameMode = 1) {
		host.On([&] {
			test::SetHostContexts(0, gameMode);
			return api::XSessionCreate(0x2F, 0, 5, 1, nullptr, &info, nullptr, &session);
		});
		hub.Pump();
	}
};

// The second call with an overlapped, as the finder makes it; the size call first.
struct Pending {
	Query q;
	DWORD cb = 0;
	std::vector<uint8_t> buffer;
	XOVERLAPPED ov{};
	DWORD ret = 0;
	XSESSION_SEARCHRESULT_HEADER* header() { return reinterpret_cast<XSESSION_SEARCHRESULT_HEADER*>(buffer.data()); }
	void Start(Peer& peer) {
		peer.On([&] {
			CHECK_EQ(api::XSessionSearchEx(kProcEndless, 0, 10, 1, 1, 3, q.properties, q.contexts, &cb, nullptr, &ov), kErrorInsufficientBuffer);
			buffer.assign(cb, 0);
			ret = api::XSessionSearchEx(kProcEndless, 0, 10, 1, 1, 3, q.properties, q.contexts, &cb, header(), &ov);
			return 0;
		});
	}
	// Until the waiter completes it (bounded: the tests' waits are short).
	bool Done(int spins = 20000) {
		for (int i = 0; i < spins && OverlappedPending(ov); ++i) std::this_thread::sleep_for(std::chrono::microseconds(100));
		return !OverlappedPending(ov);
	}
};

void GuestWaitsForTheRoomHost() {
	EarlyRoom room;
	Pending p;
	p.Start(room.guest);
	CHECK_EQ(p.ret, kErrorIoPending);
	CHECK(OverlappedPending(p.ov));   // the game sees it pending, not "0 results"
	CHECK(room.guest.HasLine("no session of the room host (seat 0) cached yet: waiting up to 10000 ms"));
	room.HostCreates();               // the record arrives: the search completes with it
	CHECK(p.Done());
	CHECK_EQ(static_cast<DWORD>(p.ov.InternalLow), DWORD{ERROR_SUCCESS});
	CHECK_EQ(api::XGetOverlappedExtendedError(&p.ov), S_OK);
	CHECK_EQ(p.header()->dwSearchResults, 1u);
	CHECK(p.header()->pResults[0].info.sessionID == room.info.sessionID);
	CHECK(room.guest.HasLine("room session from seat 0"));
	CHECK(room.guest.HasLine("(the room host's session came) -> 0 (completed)"));
	// Once it is cached the next search answers at once.
	Pending again;
	again.Start(room.guest);
	CHECK(!OverlappedPending(again.ov));
	CHECK_EQ(again.header()->dwSearchResults, 1u);
}

void GuestWaitIsBounded() {
	EarlyRoom room;
	room.guest.sessions().SetRoomHostWaitMs(30);
	Pending p;
	p.Start(room.guest);
	CHECK_EQ(p.ret, kErrorIoPending);
	CHECK(p.Done());
	CHECK_EQ(static_cast<DWORD>(p.ov.InternalLow), DWORD{ERROR_SUCCESS});
	CHECK_EQ(p.header()->dwSearchResults, 0u);
	CHECK(room.guest.HasLine("(none came): no session cached from the room -> 0 (completed)"));
	CHECK(room.guest.HasLine("results 0 after"));
	CHECK(room.guest.HasLine("no session cached from the room"));
	// Without an overlapped it blocks as long, then answers.
	room.guest.On([&] {
		Query q;
		DWORD cb = 0;
		api::XSessionSearchEx(kProcEndless, 0, 10, 1, 1, 3, q.properties, q.contexts, &cb, nullptr, nullptr);
		std::vector<uint8_t> buffer(cb);
		auto* header = reinterpret_cast<XSESSION_SEARCHRESULT_HEADER*>(buffer.data());
		CHECK_EQ(api::XSessionSearchEx(kProcEndless, 0, 10, 1, 1, 3, q.properties, q.contexts, &cb, header, nullptr), DWORD{ERROR_SUCCESS});
		CHECK_EQ(header->dwSearchResults, 0u);
		return 0;
	});
}

// The game cancels, memsets and reissues the same XOVERLAPPED (XLIVE_API §3): the cancelled waiter writes neither
// the buffer nor ov, so the reissued op on it is not finished by the old one (review F-NAT-1).
void CancelledWaitWritesNothing() {
	EarlyRoom room;
	room.guest.sessions().SetRoomHostWaitMs(500);   // long enough that the cancel comes first
	Pending p;
	p.Start(room.guest);
	CHECK_EQ(p.ret, kErrorIoPending);
	const DWORD cancel = room.guest.On([&] { return api::XCancelOverlapped(&p.ov); });
	CHECK_EQ(cancel, DWORD{ERROR_SUCCESS});
	CHECK_EQ(static_cast<DWORD>(p.ov.InternalLow), DWORD{kErrorCancelled});
	CHECK(room.guest.HasLine("cancelled: its waiter will not complete it"));
	// As the game does: memset, and the overlapped is pending again for its next op.
	std::memset(&p.ov, 0, sizeof p.ov);
	p.ov.InternalLow = kErrorIoPending;
	std::fill(p.buffer.begin(), p.buffer.end(), uint8_t{0xAB});
	for (int i = 0; i < 5000 && !room.guest.HasLine("cancelled after"); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(1));
	CHECK(room.guest.HasLine("not completed"));
	CHECK_EQ(static_cast<DWORD>(p.ov.InternalLow), DWORD{kErrorIoPending});   // the old waiter did not finish it
	CHECK(std::all_of(p.buffer.begin(), p.buffer.end(), [](uint8_t b) { return b == 0xAB; }));
	CHECK(!room.guest.HasLine("(none came): no session cached from the room -> 0 (completed)"));
	// A cancel of a finished op is a no-op for the search side.
	CHECK(!room.guest.sessions().CancelSearch(&p.ov));
}

void HostRecordStillFiltered() {
	EarlyRoom room;
	Pending p;
	p.q.contexts[1].dwValue = 2;      // the guest asks for Scramble
	p.Start(room.guest);
	CHECK_EQ(p.ret, kErrorIoPending);
	room.HostCreates(1);              // the host's Endless session: it arrives, and does not match
	CHECK(p.Done());
	CHECK_EQ(p.header()->dwSearchResults, 0u);
	CHECK(room.guest.HasLine("seat 0 context 0x"));   // the reason names the filter
}

void NoWaitOutsideARoomOrOnTheHost() {
	// The room host itself, and a client with no seat in an Ember room, answer at once (nothing cached: 0).
	EarlyRoom room;
	Pending host;
	host.Start(room.host);
	CHECK(!OverlappedPending(host.ov));
	CHECK_EQ(host.header()->dwSearchResults, 0u);
	FakeHub other;
	Peer alone{other, 0x00090000E2E00009ull, "alone"};   // never started: no seat
	Pending p;
	p.Start(alone);
	CHECK(!OverlappedPending(p.ov));
	CHECK_EQ(p.header()->dwSearchResults, 0u);
	CHECK(!alone.HasLine("waiting up to"));
}

int main() {
	GuestWaitsForTheRoomHost();
	GuestWaitIsBounded();
	CancelledWaitWritesNothing();
	HostRecordStillFiltered();
	NoWaitOutsideARoomOrOnTheHost();
	GuestFindsTheHosts();
	FiltersAndHidden();
	SearchById();
	ShortBufferTakesWholeResults();
	std::puts("SfxtXliveSearch: ok");
	return 0;
}
