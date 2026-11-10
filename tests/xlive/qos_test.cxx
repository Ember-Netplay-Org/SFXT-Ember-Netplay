// QoS (XLIVE_API §7, D11): the host's listen data reaches a guest's lookup through the room record; the lookup is
// complete at return (pending 0) with the bridge's rtt; a disabled listen sets TARGET_DISABLED; a member that is
// gone answers complete but not contacted with rtt 0xFFFF; release frees; the service lookup fails (there is no LIVE
// service) and clears its pointer.
#include "session_peer.hxx"
#include "test_support.hxx"

using namespace xlive;
using xlive::fake::FakeHub;
using xlive::test::Peer;

namespace {

// What the game listens with (0x7AFE00, 0x7B10C0): enable at 64000 bps, then 12 bytes of strategy data.
constexpr DWORD kOpenFlags = kQosListenEnable | kQosListenSetBitsPerSec;
constexpr BYTE kStrategyData[12] = {0, 0, 0, 0, 7, 0, 0, 0, 3, 0, 0, 0};

struct Lookup {
	XNQOS* qos = nullptr;
	INT ret = -1;
};

Lookup LookUp(Peer& peer, const XNADDR& host, const XNKID& id, WSAEVENT event = nullptr) {
	return peer.On([&] {
		const XNADDR* addresses[1] = {&host};
		const XNKID* ids[1] = {&id};
		XNKEY key{};
		const XNKEY* keys[1] = {&key};
		Lookup l;
		// The finder's call (0x7BE170): 8 probes, 32768 bps, no service ids.
		l.ret = api::XNetQosLookup(1, addresses, ids, keys, 0, nullptr, nullptr, 8, 0x8000, 0, event, &l.qos);
		return l;
	});
}

void ListenDataReachesTheGuest() {
	FakeHub hub;
	Peer host(hub, 0x00090000E2E00000ull, "host");
	Peer guest(hub, 0x00090000E2E00001ull, "guest");
	host.Start();
	guest.Start();
	hub.Pump();
	XSESSION_INFO info{};
	HANDLE session = nullptr;
	host.On([&] {
		api::XSessionCreate(0x2F, 0, 5, 1, nullptr, &info, nullptr, &session);
		CHECK_EQ(api::XNetQosListen(&info.sessionID, nullptr, 0, 64000, kOpenFlags), 0);
		CHECK_EQ(api::XNetQosListen(&info.sessionID, kStrategyData, sizeof kStrategyData, 0, kQosListenSetData), 0);
		return 0;
	});
	CHECK(host.sessions().AdvertOf(session)->qosEnabled);
	CHECK_EQ(host.sessions().SessionOf(session)->qosBitsPerSec, 64000u);
	hub.SetRtt(host.Self().seat, 42);
	hub.Pump();

	HANDLE event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
	Lookup l = LookUp(guest, info.hostAddress, info.sessionID, event);
	CHECK_EQ(l.ret, 0);
	CHECK_EQ(WaitForSingleObject(event, 0), DWORD{WAIT_OBJECT_0});
	CloseHandle(event);
	CHECK_EQ(l.qos->cxnqos, 1u);
	CHECK_EQ(l.qos->cxnqosPending, 0u);   // the game's poll is done on its first read
	const XNQOSINFO& entry = l.qos->axnqosinfo[0];
	CHECK_EQ(entry.bFlags, BYTE{kQosComplete | kQosTargetContacted | kQosDataReceived});
	CHECK_EQ(entry.wRttMedInMsecs, 42);
	CHECK_EQ(entry.wRttMinInMsecs, 42);
	CHECK_EQ(entry.cbData, WORD{sizeof kStrategyData});
	CHECK(std::memcmp(entry.pbData, kStrategyData, sizeof kStrategyData) == 0);
	CHECK_EQ(api::XNetQosRelease(l.qos), 0);

	// Closed (flag 2): contacted, disabled, no data. Then reopened.
	host.On([&] { return api::XNetQosListen(&info.sessionID, nullptr, 0, 0, kQosListenDisable); });
	hub.Pump();
	l = LookUp(guest, info.hostAddress, info.sessionID);
	CHECK_EQ(l.qos->axnqosinfo[0].bFlags, BYTE{kQosComplete | kQosTargetContacted | kQosTargetDisabled});
	CHECK_EQ(l.qos->axnqosinfo[0].cbData, 0);
	api::XNetQosRelease(l.qos);

	// Release (before Delete) clears what is served; a listen on an XNKID that is not ours is accepted and ignored.
	host.On([&] {
		CHECK_EQ(api::XNetQosListen(&info.sessionID, nullptr, 0, 0, kQosListenRelease), 0);
		XNKID other{};
		CHECK_EQ(api::XNetQosListen(&other, kStrategyData, sizeof kStrategyData, 0, kQosListenSetData), 0);
		CHECK_EQ(api::XNetQosListen(nullptr, nullptr, 0, 0, kQosListenEnable), WSAEINVAL);
		return 0;
	});
	CHECK(host.sessions().AdvertOf(session)->qos.empty());
	CHECK(host.HasLine("XNetQosListen flags 0x4 size 12 (no host session) -> 0"));

	// A member that left: complete, not contacted, rtt unknown (the lobby shows no bars).
	const XNADDR hostAddress = info.hostAddress;
	host.bridge.BreakLink();
	hub.Pump();
	l = LookUp(guest, hostAddress, info.sessionID);
	CHECK_EQ(l.ret, 0);
	CHECK_EQ(l.qos->cxnqosPending, 0u);
	CHECK_EQ(l.qos->axnqosinfo[0].bFlags, BYTE{kQosComplete});
	CHECK_EQ(l.qos->axnqosinfo[0].wRttMedInMsecs, kQosRttUnknown);
	api::XNetQosRelease(l.qos);
	CHECK(guest.HasLine("XNetQosLookup count 1 -> 0"));
}

void LookupLimits() {
	FakeHub hub;
	Peer guest(hub, 0x00090000E2E00001ull, "guest");
	guest.Start();
	hub.Pump();
	guest.On([&] {
		std::vector<XNADDR> unknown(kQosMaxLookups + 1);
		std::vector<const XNADDR*> addresses;
		for (const XNADDR& a : unknown) addresses.push_back(&a);
		XNQOS* qos = nullptr;
		CHECK_EQ(api::XNetQosLookup(kQosMaxLookups + 1, addresses.data(), nullptr, nullptr, 0, nullptr, nullptr, 8, 0, 0,
			nullptr, &qos), WSAEINVAL);
		CHECK_EQ(api::XNetQosLookup(kQosMaxLookups, addresses.data(), nullptr, nullptr, 0, nullptr, nullptr, 8, 0, 0,
			nullptr, &qos), 0);
		CHECK_EQ(qos->cxnqos, kQosMaxLookups);
		for (UINT i = 0; i < kQosMaxLookups; ++i) CHECK_EQ(qos->axnqosinfo[i].wRttMedInMsecs, kQosRttUnknown);
		api::XNetQosRelease(qos);
		return 0;
	});
}

void ServiceLookup() {
	// No LIVE service: the lookup fails and clears the answer, so OnlineStateNotifier_XLive arms no check (a zero
	// timeout check there raised ID_DLG_NET_0303 on entering Online Battle). With or without a Context.
	auto* stale = reinterpret_cast<XNQOS*>(static_cast<uintptr_t>(0x1234));
	XNQOS* service = stale;
	CHECK(api::XNetQosServiceLookup(0, nullptr, &service) != 0);
	CHECK(service == nullptr);
	FakeHub hub;
	Peer member(hub, 0x00090000E2E00002ull, "member");
	member.Start();
	hub.Pump();
	HANDLE event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
	const INT seated = member.On([&] {
		service = stale;
		return api::XNetQosServiceLookup(0, event, &service);
	});
	CHECK(seated != 0);
	CHECK(service == nullptr);
	CHECK_EQ(WaitForSingleObject(event, 0), DWORD{WAIT_TIMEOUT});   // nothing completed, nothing signalled
	CloseHandle(event);
	CHECK_EQ(api::XNetQosServiceLookup(0, nullptr, nullptr), WSAEINVAL);
	CHECK_EQ(api::XNetQosRelease(nullptr), 0);
}

} // namespace

int main() {
	ListenDataReachesTheGuest();
	LookupLimits();
	ServiceLookup();
	std::puts("SfxtXliveQos: ok");
	return 0;
}
