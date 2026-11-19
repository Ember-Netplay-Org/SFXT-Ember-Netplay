// One xlive instance: its link, identity, room members, log and modules. The game has one; a test makes one per
// member it plays, all in one process, and points each thread at its own with Context::Scope.
//
// The modules are other packages' types (XC1: SessionModule in Session.cxx, XC2: SocketModule in Sockets.cxx); the
// hooks below are declared here so XD's DllMain and the tests create them the same way. A module that wants
// transport events registers a listener on the Context when it is created.
#pragma once

#include "ITransport.hxx"
#include "Log.hxx"
#include "Members.hxx"
#include "Ports.hxx"

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace xlive {

struct SessionModule;
struct SocketModule;

// Who this xlive is (BUILD_PLAN I1). XC1's Identity.cxx fills it from SFXT_XUID, SFXT_INSTANCE and SFXT_NAME (I11);
// tests set it directly.
struct Identity {
	uint64_t xuid = 0;                // the online XUID, 0x0009 << 48 | ...
	std::string name = "Player";      // ASCII, at most kMaxUserName characters; read it with Context::Name once started
	bool nameFixed = false;           // SFXT_NAME set it: Settings never renames (the e2e harness's names stay)
	std::string fallbackName = "Player";   // NAME: the Windows user's display name, for a rename to nothing usable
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
	SessionModule* sessions = nullptr;   // owned through CreateSessionModule/DestroySessionModule
	SocketModule* sockets = nullptr;     // owned through CreateSocketModule/DestroySocketModule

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

	// The name the game and the next HELLO get (NAME): the sidecar may change it while the game runs, so id.name is
	// read and written under a lock once the context is started.
	std::string Name() const;
	void SetName(const std::string& name);

	// Starts the transport with a HELLO from id and settings, with this context as its listener.
	void Start(ITransport& bridge);
	void Stop();

	// ITransportListener: Members applies seat, member and link events first, then every module sees each event.
	void OnLinkUp() override;
	void OnLinkDown() override;
	void OnSeat(const link::Seat&) override;
	void OnMember(const link::Member&) override;
	void OnDeny(link::DenyReason) override;
	void OnTcpIncoming(const link::TcpIncoming&) override;
	void OnTcpAccepted(uint32_t conn) override;
	void OnTcpRefused(uint32_t conn) override;
	void OnTcpData(uint32_t conn, const uint8_t* bytes, size_t size) override;
	void OnTcpFin(uint32_t conn) override;
	void OnTcpReset(uint32_t conn) override;
	void OnSession(uint8_t hostSeat, const link::SessionRecord&) override;
	void OnSessionDel(uint8_t hostSeat, const XNKID&) override;
	void OnLine(uint8_t srcSeat, const std::string& utf8) override;
	void OnDatagram(link::DatagramKind kind, uint8_t srcSeat, uint16_t srcPort, uint16_t dstPort, const uint8_t* payload,
		size_t size) override;

private:
	template <typename Event>
	void Each(Event event) {
		for (ITransportListener* listener : listeners_) event(*listener);
	}

	std::vector<ITransportListener*> listeners_;
	mutable std::mutex nameLock_;
};

// Implemented by XC1 (Session.cxx) and XC2 (Sockets.cxx).
SessionModule* CreateSessionModule(Context& context);
void DestroySessionModule(SessionModule* module);
SocketModule* CreateSocketModule(Context& context);
void DestroySocketModule(SocketModule* module);

} // namespace xlive
