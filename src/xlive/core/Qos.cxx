// QoS (XLIVE_API §7): the host's XNetQosListen state rides in its SessionRecord, and a lookup answers from the room's
// records and the bridge's MEMBER rtts. Nothing is probed: every lookup is complete when it returns (cxnqosPending 0,
// D11), and the game's poll (0x7BDF50 / C 0x7BD6F0) reads the answer on its next frame.
#include "Api.hxx"
#include "Session.hxx"

#include <cstdlib>
#include <cstring>

namespace xlive {
namespace {

struct LookupAnswer {
	BYTE flags = kQosComplete;
	WORD rtt = kQosRttUnknown;
	std::vector<uint8_t> data;
};

} // namespace

bool SessionModule::QosListen(const XNKID& xnkid, const BYTE* data, UINT size, DWORD bitsPerSec, DWORD flags) {
	HANDLE h = HostHandleOf(xnkid);
	if (!h) return false;
	DWORD r = Mutate(h, [&](LocalSession& s) {
		if (flags & kQosListenEnable) s.qosEnabled = true;
		if (flags & kQosListenDisable) s.qosEnabled = false;
		if (flags & kQosListenSetData) s.qosData.assign(data, data + (data ? size : 0));
		if (flags & kQosListenSetBitsPerSec) s.qosBitsPerSec = bitsPerSec;
		if (flags & kQosListenRelease) {
			// Teardown (before Delete): nothing is served any more.
			s.qosEnabled = false;
			s.qosData.clear();
		}
		return DWORD{ERROR_SUCCESS};
	});
	return r == ERROR_SUCCESS;
}

INT SessionModule::QosLookup(UINT count, const XNADDR* const* addresses, const XNKID* const* ids, XNQOS** out) const {
	if (!out || count > kQosMaxLookups || (count && !addresses)) return WSAEINVAL;
	std::vector<LookupAnswer> answers(count);
	{
		std::lock_guard<std::mutex> hold(lock_);
		for (UINT i = 0; i < count; ++i) {
			if (!addresses[i]) continue;
			std::optional<MemberRecord> member = context_.members.ByXnAddr(*addresses[i]);
			// A member that left or was never in the room: complete, but not contacted (no bars).
			if (!member || !member->up) continue;
			LookupAnswer& a = answers[i];
			a.flags = kQosComplete | kQosTargetContacted;
			a.rtt = member->rttMs;
			const RemoteSession* session = FindRemote(member->seat, ids ? ids[i] : nullptr);
			if (session && session->record.qosEnabled) {
				a.flags |= kQosDataReceived;
				a.data = session->record.qos;
			} else if (session) {
				a.flags |= kQosTargetDisabled;
			}
		}
	}
	// One block: the header, the entries, then each entry's data, so XNetQosRelease is a single free.
	const size_t entries = count ? count : 1;   // XNQOS declares one entry
	size_t size = offsetof(XNQOS, axnqosinfo) + entries * sizeof(XNQOSINFO);
	for (const LookupAnswer& a : answers) size += a.data.size();
	auto* qos = static_cast<XNQOS*>(std::calloc(1, size));
	if (!qos) return WSAENOBUFS;
	qos->cxnqos = count;
	qos->cxnqosPending = 0;
	uint8_t* data = reinterpret_cast<uint8_t*>(qos->axnqosinfo + entries);
	for (UINT i = 0; i < count; ++i) {
		XNQOSINFO& info = qos->axnqosinfo[i];
		const LookupAnswer& a = answers[i];
		info.bFlags = a.flags;
		info.wRttMinInMsecs = a.rtt;
		info.wRttMedInMsecs = a.rtt;
		if (!a.data.empty()) {
			std::memcpy(data, a.data.data(), a.data.size());
			info.pbData = data;
			info.cbData = static_cast<WORD>(a.data.size());
			data += a.data.size();
		}
	}
	*out = qos;
	return 0;
}

INT SessionModule::QosRelease(XNQOS* qos) {
	std::free(qos);
	return 0;
}

const RemoteSession* SessionModule::FindRemote(uint8_t hostSeat, const XNKID* xnkid) const {
	for (const RemoteSession& r : room_) {
		if (r.hostSeat == hostSeat && (!xnkid || r.record.xnkid == *xnkid)) return &r;
	}
	return nullptr;
}

} // namespace xlive

namespace xlive::api {

INT XNetQosListen(const XNKID* pxnkid, const BYTE* pb, UINT cb, DWORD dwBitsPerSec, DWORD dwFlags) {
	SessionModule* m = CurrentSessions();
	if (!m) return WSANOTINITIALISED;
	if (!pxnkid) return WSAEINVAL;
	// A listen on an XNKID that is not our open host session has nothing to serve; LIVE accepts it all the same.
	bool hosted = m->QosListen(*pxnkid, pb, cb, dwBitsPerSec, dwFlags);
	m->log().Printf("XNetQosListen flags 0x%x size %u%s -> 0", dwFlags, cb, hosted ? "" : " (no host session)");
	return 0;
}

INT XNetQosLookup(UINT cxna, const XNADDR* apxna[], const XNKID* apxnkid[], const XNKEY* apxnkey[], UINT cina,
	const IN_ADDR aina[], const DWORD adwServiceId[], UINT cProbes, DWORD dwBitsPerSec, DWORD dwFlags, WSAEVENT hEvent,
	XNQOS** ppxnqos) {
	(void)apxnkey;
	(void)aina;
	(void)adwServiceId;
	(void)cProbes;
	(void)dwBitsPerSec;
	(void)dwFlags;
	SessionModule* m = CurrentSessions();
	if (!m) return WSANOTINITIALISED;
	// Service lookups by IN_ADDR (cina) are LIVE servers Ember does not have; the game always passes 0 (TRANSPORT §6).
	INT r = cina ? WSAEINVAL : m->QosLookup(cxna, apxna, apxnkid, ppxnqos);
	if (r == 0 && hEvent) SetEvent(hEvent);
	m->log().Printf("XNetQosLookup count %u -> %d", cxna, r);
	return r;
}

INT XNetQosRelease(XNQOS* pxnqos) { return SessionModule::QosRelease(pxnqos); }

// There is no LIVE service to probe, so there is no service QoS: the lookup fails at once and writes no answer. The
// game's one caller, OnlineStateNotifier_XLive's start (C 0x7A82C0, S 0x7A8B30), then arms no check. Answering
// "contacted" is not enough: the Online Battle menu starts that check with a timeout of 0 (C 0xA86F5B: (0.0, 0.0, 0)),
// and the notifier's tick (C 0x7A8210) tests the timeout before the answer, so any tick after the start's own frame
// reported "Disconnected from Games for Windows - LIVE." (ID_DLG_NET_0303) and left the menu (FLOW, XLIVE_API §7).
// A lost room shows as the sessions' own TCP disconnects instead.
INT XNetQosServiceLookup(DWORD dwFlags, WSAEVENT hEvent, XNQOS** ppxnqos) {
	(void)dwFlags;
	(void)hEvent;
	if (!ppxnqos) return WSAEINVAL;
	*ppxnqos = nullptr;
	if (SessionModule* m = CurrentSessions()) m->log().Printf("XNetQosServiceLookup -> %d (no LIVE service)", WSAEOPNOTSUPP);
	return WSAEOPNOTSUPP;
}

} // namespace xlive::api
