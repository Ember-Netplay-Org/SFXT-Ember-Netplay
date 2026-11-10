// The room host's invite (HOOKS, XLIVE_API §9.1): a guest seated in an Ember room accepts an invite to the room host's
// cached session; XN_LIVE_INVITE_ACCEPTED (param 0) reaches the game's LIVE listener and XInviteGetAcceptedInfo answers
// the host's XSESSION_INFO (the XNADDR from the room), the guest as invitee, the host as inviter and SFxT's title. Not
// yet when nothing of seat 0 is cached (the caller asks again); never on the room host or without a seat. An open
// session goes before a closed one; the host's SESSION_DEL of it, or a new seat, forgets the invite.
#include "session_peer.hxx"
#include "test_support.hxx"

#include <cstring>
#include <vector>

using namespace xlive;
using xlive::fake::FakeHub;
using xlive::test::Peer;

namespace {

using Result = SessionModule::InviteResult;

struct Room {
	FakeHub hub;
	Peer host{hub, 0x00090000E2E00000ull, "host"};
	Peer guest{hub, 0x00090000E2E00001ull, "guest"};
	HANDLE listener = nullptr;

	Room() {
		host.Start();
		guest.Start();
		hub.Pump();
		// The game's per-frame listener (CsSystemImplXenon, areas 0xA7), its startup messages taken.
		listener = guest.On([] { return api::XNotifyCreateListener(0xA7); });
		Invites();
	}

	HANDLE HostCreates(XSESSION_INFO& info, DWORD flags = 0x2F) {
		HANDLE session = nullptr;
		host.On([&] {
			test::SetHostContexts();
			return api::XSessionCreate(flags, 0, 5, 1, nullptr, &info, nullptr, &session);
		});
		hub.Pump();
		return session;
	}

	// The invite notifications the guest's listener holds (each one's param).
	std::vector<ULONG_PTR> Invites() {
		std::vector<ULONG_PTR> params;
		guest.On([&] {
			DWORD id = 0;
			ULONG_PTR param = 0;
			while (api::XNotifyGetNext(listener, 0, &id, &param))
				if (id == kNotifyLiveInviteAccepted) params.push_back(param);
			return 0;
		});
		return params;
	}

	DWORD Accepted(XINVITE_INFO& info, DWORD user = 0) {
		std::memset(&info, 0xCD, sizeof info);
		return guest.On([&] { return api::XInviteGetAcceptedInfo(user, &info); });
	}
};

void NotYetWithoutTheHostsSession() {
	Room room;
	CHECK(room.guest.sessions().AcceptRoomInvite() == Result::NoHostSession);
	CHECK(room.guest.HasLine("no session of the room host (seat 0) cached yet"));
	CHECK(room.Invites().empty());
	XINVITE_INFO info;
	CHECK_EQ(room.Accepted(info), kNoAcceptedInvite);
}

void GuestAcceptsTheHostsSession() {
	Room room;
	XSESSION_INFO hostInfo{};
	room.HostCreates(hostInfo);
	CHECK(room.guest.sessions().AcceptRoomInvite() == Result::Posted);
	const std::vector<ULONG_PTR> posted = room.Invites();
	CHECK_EQ(posted.size(), size_t{1});
	CHECK_EQ(posted[0], ULONG_PTR{0});
	CHECK(room.guest.HasLine("XN_LIVE_INVITE_ACCEPTED posted"));

	XINVITE_INFO info;
	CHECK_EQ(room.Accepted(info), DWORD{ERROR_SUCCESS});
	CHECK_EQ(info.xuidInvitee, room.guest.context.id.xuid);
	CHECK_EQ(info.xuidInviter, room.host.context.id.xuid);
	CHECK_EQ(info.dwTitleID, kTitleId);
	CHECK(info.fFromGameInvite == TRUE);
	CHECK(info.hostInfo.sessionID == hostInfo.sessionID);
	CHECK(std::memcmp(&info.hostInfo.keyExchangeKey, &hostInfo.keyExchangeKey, sizeof hostInfo.keyExchangeKey) == 0);
	const MemberRecord host = room.host.Self();
	CHECK(std::memcmp(&info.hostInfo.hostAddress, &host.xnaddr, sizeof host.xnaddr) == 0);
	CHECK(room.guest.HasLine("XInviteGetAcceptedInfo 0 session "));
	// Asked again (the game may), the same answer; user 1 has none.
	XINVITE_INFO again;
	CHECK_EQ(room.Accepted(again), DWORD{ERROR_SUCCESS});
	CHECK(again.hostInfo.sessionID == hostInfo.sessionID);
	CHECK_EQ(room.Accepted(again, 1), kNoAcceptedInvite);
}

void NeverOnTheHostOrWithoutASeat() {
	Room room;
	XSESSION_INFO hostInfo{};
	room.HostCreates(hostInfo);
	CHECK(room.host.sessions().AcceptRoomInvite() == Result::RoomHost);
	FakeHub other;
	Peer alone{other, 0x00090000E2E00009ull, "alone"};   // never started: no seat
	CHECK(alone.sessions().AcceptRoomInvite() == Result::NoSeat);
	XINVITE_INFO info;
	CHECK_EQ(room.host.On([&] { return api::XInviteGetAcceptedInfo(0, &info); }), kNoAcceptedInvite);
}

void OpenBeforeClosed() {
	Room room;
	XSESSION_INFO open{}, closed{};
	room.HostCreates(open);
	const HANDLE second = room.HostCreates(closed);
	room.host.On([&] { return api::XSessionModify(second, 0x2F | kSessionHiddenMask, 5, 1, nullptr); });
	room.hub.Pump();
	CHECK(room.guest.sessions().AcceptRoomInvite() == Result::Posted);
	XINVITE_INFO info;
	CHECK_EQ(room.Accepted(info), DWORD{ERROR_SUCCESS});
	CHECK(info.hostInfo.sessionID == open.sessionID);
}

void StaleInviteForgotten() {
	Room room;
	XSESSION_INFO hostInfo{};
	const HANDLE session = room.HostCreates(hostInfo);
	CHECK(room.guest.sessions().AcceptRoomInvite() == Result::Posted);
	room.host.On([&] { return api::XSessionDelete(session, nullptr); });
	room.hub.Pump();
	XINVITE_INFO info;
	CHECK_EQ(room.Accepted(info), kNoAcceptedInvite);
	CHECK(room.guest.sessions().AcceptRoomInvite() == Result::NoHostSession);
}

} // namespace

int main() {
	NotYetWithoutTheHostsSession();
	GuestAcceptsTheHostsSession();
	NeverOnTheHostOrWithoutASeat();
	OpenBeforeClosed();
	StaleInviteForgotten();
	std::puts("SfxtXliveInvite: ok");
	return 0;
}
