// XC1's user module of one xlive Context: the signed-in user's contexts and properties, the polled calls' log
// dedupe, and the notification listeners with their tagged handles (XLIVE_API §4-§5). The sessions, search and QoS
// this module also held were the game's online flow's, which is gone (PIVOT_SF4_STYLE.md): those ordinals now fail as
// "no session" (ApiSession.cxx), and nothing is advertised on the link.
//
// Locking: the game's threads call in. One lock guards the module's state; it is never held while calling the log.
#pragma once

#include "Context.hxx"
#include "Handles.hxx"
#include "Notify.hxx"

#include <array>
#include <cstdint>
#include <map>
#include <mutex>
#include <vector>

namespace xlive {

constexpr DWORD kMaxLocalUsers = 4;                          // XUSER_MAX_COUNT; only user 0 signs in
// Every API call before XLiveInitializeEx built the Context and this module.
constexpr DWORD kErrorNotInitialised = ERROR_SERVICE_NOT_ACTIVE;
constexpr DWORD kErrorNotSignedIn = ERROR_NOT_LOGGED_ON;      // users 1..3
// An X property id names its XUSER_DATA type in its top nibble (0x1... int32, 0x2... int64, 0x4... UTF-16).
constexpr unsigned kPropertyTypeShift = 28;
constexpr BYTE PropertyTypeOf(DWORD propertyId) { return static_cast<BYTE>(propertyId >> kPropertyTypeShift); }

// XUserSetContext and XUserSetProperty, per local user.
struct UserData {
	std::vector<link::SessionContext> contexts;
	std::vector<link::SessionProperty> properties;
};

// XUserSetProperty's bytes as the value a property carries (its type from the id).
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

struct UserModule {
public:
	explicit UserModule(Context& context) : context_(context) {}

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
	// Frees an Ember handle. False if not open.
	bool Close(HANDLE h);

private:
	Context& context_;
	HandleTable handles_;
	Notifications notifications_;

	mutable std::mutex lock_;
	std::array<UserData, kMaxLocalUsers> users_;
	std::map<std::pair<PollKey, DWORD>, uint64_t> polled_;
};

// The calling thread's module (Context::Current()->users), or null before XLiveInitializeEx.
UserModule* CurrentUsers();

} // namespace xlive
