// Notifications and handle routing (XLIVE_API §5, D14): the game's two listeners get SIGNINCHANGED and
// LIVE_CONNECTIONCHANGED once, on the first XNotifyGetNext; the area mask filters; the message filter picks by id;
// XCloseHandle frees Ember handles and refuses every other one quietly; XEnumerate answers an offline
// enumerator's -1 (and any foreign handle) with no items, as the compat stub Ember replaced did (§10b).
#include "Api.hxx"
#include "Notify.hxx"
#include "test_support.hxx"

#include <vector>

using namespace xlive;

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

void StartupMessagesOnce() {
	// As the game makes them: 0xEF at XLive init (never polled), 0xA7 in CsSystemImplXenon::vf1.
	HANDLE init = api::XNotifyCreateListener(0xEF);
	HANDLE system = api::XNotifyCreateListener(0xA7);
	HANDLE friendsOnly = api::XNotifyCreateListener(0x04);   // XNOTIFY_FRIENDS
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

	CHECK(api::XCloseHandle(system));
	CHECK(!api::XCloseHandle(system));
	CHECK_EQ(GetLastError(), DWORD{ERROR_INVALID_HANDLE});
	CHECK(Drain(system).empty());
	CHECK(api::XCloseHandle(init));
	CHECK(api::XCloseHandle(friendsOnly));
	CHECK(api::XCloseHandle(later));
}

void ARemovedListenerHearsNothing() {
	Notifications notifications;
	HANDLE listener = notifications.AddListener(kNotifySystem | kNotifyLive);
	DWORD id = 0;
	ULONG_PTR param = 0;
	CHECK(notifications.Next(listener, 0, &id, &param));   // the startup messages arrive first
	CHECK_EQ(id, kNotifySigninChanged);
	CHECK(notifications.Next(listener, 0, &id, &param));
	CHECK_EQ(id, kNotifyLiveConnectionChanged);
	CHECK(!notifications.Next(listener, 0, &id, &param));
	CHECK(notifications.RemoveListener(listener));
	CHECK(!notifications.RemoveListener(listener));
	CHECK(!notifications.Next(listener, 0, &id, &param));
}

void HandlesRoute() {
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
}

void HandleNumbersAreTaggedAndRemembered() {
	Notifications notifications;
	HANDLE first = notifications.AddListener(kNotifySystem);
	CHECK_EQ(reinterpret_cast<uintptr_t>(first), uintptr_t{kHandleTag | 1});
	HANDLE second = notifications.AddListener(kNotifySystem);
	CHECK_EQ(reinterpret_cast<uintptr_t>(second), uintptr_t{kHandleTag | 2});
	CHECK(notifications.RemoveListener(first));
	CHECK(!notifications.RemoveListener(first));
	CHECK(!notifications.RemoveListener(INVALID_HANDLE_VALUE));
	CHECK(!IsEmberHandle(INVALID_HANDLE_VALUE));
	CHECK(!IsEmberHandle(nullptr));
}

} // namespace

int main() {
	StartupMessagesOnce();
	ARemovedListenerHearsNothing();
	HandlesRoute();
	HandleNumbersAreTaggedAndRemembered();
	std::puts("SfxtXliveNotify: ok");
	return 0;
}
