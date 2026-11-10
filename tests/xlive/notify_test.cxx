// Notifications and handle routing (XLIVE_API §5, D14): the game's two listeners get SIGNINCHANGED and
// LIVE_CONNECTIONCHANGED once, on the first XNotifyGetNext; the area mask filters; the message filter picks by id; the
// queue keeps order; XCloseHandle frees Ember handles and refuses every other one quietly; XEnumerate answers an
// offline enumerator's -1 (and any foreign handle) with no items, as the compat stub Ember replaced did (§10b).
#include "session_peer.hxx"
#include "test_support.hxx"

#include <vector>

using namespace xlive;
using xlive::fake::FakeHub;
using xlive::test::Peer;

namespace {

struct Message {
	DWORD id;
	ULONG_PTR param;
};

std::vector<Message> Drain(HANDLE listener, DWORD filter = 0) {
	std::vector<Message> got;
	DWORD id = 0;
	ULONG_PTR param = 0;
	while (api::XNotifyGetNext(listener, filter, &id, &param)) got.push_back(Message{id, param});
	return got;
}

void StartupMessagesOnce(Peer& peer) {
	peer.On([&] {
		// As the game makes them: 0xEF at XLive init (never polled), 0xA7 in CsSystemImplXenon::vf1.
		HANDLE init = api::XNotifyCreateListener(0xEF);
		HANDLE system = api::XNotifyCreateListener(0xA7);
		HANDLE friendsOnly = api::XNotifyCreateListener(kNotifyFriends);
		CHECK(init && init != INVALID_HANDLE_VALUE && IsEmberHandle(init));
		CHECK(system && IsEmberHandle(system) && system != init);

		std::vector<Message> first = Drain(system);
		CHECK_EQ(first.size(), size_t{2});
		CHECK_EQ(first[0].id, kNotifySigninChanged);
		CHECK_EQ(first[0].param, kSigninChangedUser0);
		CHECK_EQ(first[1].id, kNotifyLiveConnectionChanged);

		// The unpolled listener has them too; a message filter takes them out of order.
		std::vector<Message> live = Drain(init, kNotifyLiveConnectionChanged);
		CHECK_EQ(live.size(), size_t{1});
		CHECK_EQ(Drain(init).size(), size_t{1});
		// The area mask: a friends-only listener gets neither.
		CHECK(Drain(friendsOnly).empty());

		// Once: a later listener, and later polls, see no repeat.
		HANDLE later = api::XNotifyCreateListener(0xA7);
		CHECK(Drain(later).empty());
		CHECK(Drain(system).empty());

		// The queue for the invite path: by area, in order.
		peer.sessions().Notify(kNotifyFriendAdded, 5);
		peer.sessions().Notify(kNotifyLiveInviteAccepted, 0);
		peer.sessions().Notify(kNotifyFriendRemoved, 6);
		std::vector<Message> friends = Drain(friendsOnly);
		CHECK_EQ(friends.size(), size_t{2});
		CHECK_EQ(friends[0].id, kNotifyFriendAdded);
		CHECK_EQ(friends[0].param, ULONG_PTR{5});
		CHECK_EQ(friends[1].id, kNotifyFriendRemoved);
		std::vector<Message> all = Drain(system);
		CHECK_EQ(all.size(), size_t{3});
		CHECK_EQ(all[1].id, kNotifyLiveInviteAccepted);

		// A listener nobody drains stays bounded.
		for (int i = 0; i < 1000; ++i) peer.sessions().Notify(kNotifyMuteListChanged, i);
		std::vector<Message> bounded = Drain(init);
		CHECK_EQ(bounded.size(), kMaxQueuedNotifications);
		CHECK_EQ(bounded.back().param, ULONG_PTR{999});

		CHECK(api::XCloseHandle(system));
		CHECK(!api::XCloseHandle(system));
		CHECK_EQ(GetLastError(), DWORD{ERROR_INVALID_HANDLE});
		peer.sessions().Notify(kNotifySigninChanged, 1);
		CHECK(Drain(system).empty());
		CHECK(api::XCloseHandle(init));
		CHECK(api::XCloseHandle(friendsOnly));
		CHECK(api::XCloseHandle(later));
		return 0;
	});
	CHECK(peer.HasLine("XNotifyCreateListener 0xa7 -> "));
	CHECK(peer.HasLine("id 0x0000000a param 0x1 -> 1"));
}

void HandlesRoute(Peer& peer) {
	peer.On([&] {
		// Boot closes INVALID_HANDLE_VALUE once, and a refused achievement enumerator its -1: FALSE, quietly.
		SetLastError(0);
		CHECK(!api::XCloseHandle(INVALID_HANDLE_VALUE));
		CHECK_EQ(GetLastError(), DWORD{ERROR_INVALID_HANDLE});
		CHECK(!api::XCloseHandle(nullptr));

		// The friends enumerator's -1 (5312), and any foreign handle: no items, 18 at once, the XOVERLAPPED untouched.
		HANDLE foreign = reinterpret_cast<HANDLE>(0x00001234);
		for (HANDLE h : {INVALID_HANDLE_VALUE, foreign}) {
			DWORD items = 99;
			XOVERLAPPED ov{};
			CHECK_EQ(api::XEnumerate(h, nullptr, 0, &items, &ov), DWORD{ERROR_NO_MORE_FILES});
			CHECK_EQ(items, DWORD{0});
			CHECK_EQ(ov.InternalLow, ULONG_PTR{0});
			CHECK_EQ(api::XEnumerate(h, nullptr, 0, nullptr, nullptr), DWORD{ERROR_NO_MORE_FILES});
		}
		CHECK(!api::XCloseHandle(foreign));

		// Ember handles: an open listener is no enumerator, and closes once.
		DWORD items = 0;
		HANDLE listener = api::XNotifyCreateListener(0xA7);
		CHECK_EQ(api::XEnumerate(listener, nullptr, 0, &items, nullptr), DWORD{ERROR_INVALID_HANDLE});
		CHECK(api::XCloseHandle(listener));
		CHECK(!api::XCloseHandle(listener));
		CHECK(!api::XCloseHandle(reinterpret_cast<HANDLE>(kHandleTag | 0xABCDEF)));
		return 0;
	});
}
void HandleNumbersWrapAndSkipOpenOnes() {
	HandleTable table;
	HANDLE first = table.Allocate(HandleKind::Session);
	CHECK_EQ(reinterpret_cast<uintptr_t>(first), uintptr_t{kHandleTag | 1});
	CHECK(table.KindOf(first) == HandleKind::Session);
	HANDLE second = table.Allocate(HandleKind::Listener);
	CHECK(table.KindOf(second) == HandleKind::Listener);
	CHECK(table.Free(first));
	CHECK(!table.Free(first));
	CHECK(!table.KindOf(first));
	CHECK(!table.KindOf(INVALID_HANDLE_VALUE));
	CHECK(!IsEmberHandle(INVALID_HANDLE_VALUE));
	CHECK(!IsEmberHandle(nullptr));
}

} // namespace

int main() {
	FakeHub hub;
	Peer peer(hub, 0x00090000E2E00001ull, "host");
	peer.Start();
	hub.Pump();
	StartupMessagesOnce(peer);
	HandlesRoute(peer);
	HandleNumbersWrapAndSkipOpenOnes();
	// No Context: nothing to listen on.
	CHECK_EQ(api::XNotifyCreateListener(0xA7), static_cast<HANDLE>(nullptr));
	std::puts("SfxtXliveNotify: ok");
	return 0;
}
