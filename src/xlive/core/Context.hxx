// One xlive instance: its link, identity, room members, log and modules. The game has one; a test makes one per
// member it plays, all in one process, and points each thread at its own with Context::Scope.
//
// The modules are other packages' types (XC1: UserModule in User.cxx, XC2: SocketModule in Sockets.cxx); the
// hooks below are declared here so XD's DllMain and the tests create them the same way. A module that wants
// transport events registers a listener on the Context when it is created.
#pragma once

#include "ITransport.hxx"
#include "Log.hxx"
#include "Members.hxx"
#include "Ports.hxx"

#include <cstdint>
#include <string>
#include <vector>

namespace xlive {

struct UserModule;
struct SocketModule;

// Who this xlive is (BUILD_PLAN I1). XC1's Identity.cxx fills it from SFXT_XUID, SFXT_INSTANCE and SFXT_NAME (I11);
// tests set it directly.
struct Identity {
	uint64_t xuid = 0;                // the online XUID, 0x0009 << 48 | ...
	std::string name = "Player";      // ASCII, at most kMaxUserName characters
	uint64_t offlineXuid = kOfflineXuid;
};

// Ports and the requested seat this instance tells the bridge in HELLO (I4, I11).
struct LinkSettings {
	// B: XD fills it with PortBaseFromEnvironment (SFXT_BRIDGE_PORT in the I4 window, Ports.hxx).
	uint16_t portBase = kDefaultBridgePort;
	uint8_t requestedSeat = link::kAnySeat;   // SFXT_SEAT, honoured by the hub only
};

struct Context : ITransportListener {
	ITransport* transport = nullptr;   // not owned
	Identity id;
	LinkSettings settings;
	Members members;
	Log log;
	UserModule* users = nullptr;       // owned through CreateUserModule/DestroyUserModule
	SocketModule* sockets = nullptr;   // owned through CreateSocketModule/DestroySocketModule

	// The thread's context: the innermost Scope on this thread, else the process context (the game's threads, the
	// QoS threads included, never open a Scope). Null before XLiveInitializeEx.
	static Context* Current();
	static void SetProcess(Context* context);

	// Points this thread at a context until the scope ends, then back at whatever it was before.
	class Scope {
	public:
		explicit Scope(Context& context);
		~Scope();
		Scope(const Scope&) = delete;
		Scope& operator=(const Scope&) = delete;

	private:
		Context* previous_;
	};

	// Modules register before Start and stay until after Stop: the transport's thread walks the list unlocked.
	void AddListener(ITransportListener* listener);
	void RemoveListener(ITransportListener* listener);

	// Starts the transport with a HELLO from id and settings, with this context as its listener.
	void Start(ITransport& bridge);
	void Stop();

	// ITransportListener: Members applies seat, member and link events first, then every module sees each event.
	void OnLinkUp() override;
	void OnLinkDown() override;
	void OnSeat(const link::Seat&) override;
	void OnMember(const link::Member&) override;
	void OnDeny(link::DenyReason) override;
	void OnLine(uint8_t srcSeat, const std::string& utf8) override;

private:
	template <typename Event>
	void Each(Event event) {
		for (ITransportListener* listener : listeners_) event(*listener);
	}

	std::vector<ITransportListener*> listeners_;
};

// Implemented by XC1 (User.cxx) and XC2 (Sockets.cxx).
UserModule* CreateUserModule(Context& context);
void DestroyUserModule(UserModule* module);
SocketModule* CreateSocketModule(Context& context);
void DestroySocketModule(SocketModule* module);

} // namespace xlive
