// The room host's invite (HOOKS, XLIVE_API §9.1): a guest seated in an Ember room joins the room host's Endless lobby
// the way a GFWL invite joins it. The sidecar asks (EmberNet_AcceptRoomInvite) once the room host said `lobby open`
// (BUILD_PLAN I8); this keeps an XINVITE_INFO for the room host's cached session and posts XN_LIVE_INVITE_ACCEPTED.
// The game's notify handler (C 0x5CC790) then reads it through XInviteGetAcceptedInfo (C 0x5D07C0) and its own invite
// handler (App_InviteAccepted, C 0xB36320) closes the shown dialog, launches `Invitation`, searches the invited
// session, joins it and enters EB_Lobby (LOBBY_HOOKS §2).
#include "Api.hxx"
#include "Session.hxx"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace xlive {
namespace {

std::string Hex(const XNKID& id) {
	char text[2 * sizeof id.ab + 1];
	for (size_t i = 0; i < sizeof id.ab; ++i) std::snprintf(text + 2 * i, 3, "%02x", id.ab[i]);
	return text;
}

} // namespace

SessionModule::InviteResult SessionModule::AcceptRoomInvite() {
	const std::optional<MemberRecord> self = context_.members.Self();
	if (!self) {
		log().Printf("EmberNet: room invite: no seat in a room");
		return InviteResult::NoSeat;
	}
	if (self->seat == kRoomHostSeat) {
		log().Printf("EmberNet: room invite: this is the room host");
		return InviteResult::RoomHost;
	}
	const std::optional<MemberRecord> host = context_.members.BySeat(kRoomHostSeat);
	XINVITE_INFO info{};
	DWORD flags = 0;
	bool found = false;
	{
		std::lock_guard<std::mutex> hold(lock_);
		// The newest record of seat 0 (the room keeps them in arrival order), an open one before a closed (0x300) one.
		const auto ofHost = [](const RemoteSession& r) { return r.hostSeat == kRoomHostSeat; };
		auto pick = std::find_if(room_.rbegin(), room_.rend(),
			[&](const RemoteSession& r) { return ofHost(r) && !(r.record.flags & kSessionHiddenMask); });
		if (pick == room_.rend()) pick = std::find_if(room_.rbegin(), room_.rend(), ofHost);
		if (pick != room_.rend()) {
			info.hostInfo.sessionID = pick->record.xnkid;
			info.hostInfo.keyExchangeKey = pick->record.xnkey;
			flags = pick->record.flags;
			found = true;
		}
		if (found && host) {
			info.xuidInvitee = context_.id.xuid;
			info.xuidInviter = host->xuid;
			info.dwTitleID = kTitleId;
			info.hostInfo.hostAddress = host->xnaddr;   // from the room, as a search result has it
			info.fFromGameInvite = TRUE;
			invite_ = info;
		}
	}
	if (!found || !host) {
		log().Printf("EmberNet: room invite: %s", !host ? "the room host (seat 0) is not up" : "no session of the room host (seat 0) cached yet");
		return InviteResult::NoHostSession;
	}
	log().Printf("EmberNet: room invite: seat 0's session %s flags 0x%08x inviter 0x%016llx: XN_LIVE_INVITE_ACCEPTED posted",
		Hex(info.hostInfo.sessionID).c_str(), flags, info.xuidInviter);
	Notify(kNotifyLiveInviteAccepted, 0);
	return InviteResult::Posted;
}

DWORD SessionModule::AcceptedInvite(DWORD user, XINVITE_INFO* out) const {
	std::lock_guard<std::mutex> hold(lock_);
	if (user != 0 || !out || !invite_) return kNoAcceptedInvite;
	*out = *invite_;
	return ERROR_SUCCESS;
}

} // namespace xlive

namespace xlive::api {

DWORD XInviteGetAcceptedInfo(DWORD dwUserIndex, XINVITE_INFO* pInfo) {
	SessionModule* m = CurrentSessions();
	if (!m) return kNoAcceptedInvite;
	const DWORD ret = m->AcceptedInvite(dwUserIndex, pInfo);
	if (ret == ERROR_SUCCESS)
		m->log().Printf("XInviteGetAcceptedInfo %u session %s inviter 0x%016llx title 0x%08x -> 0", dwUserIndex,
			Hex(pInfo->hostInfo.sessionID).c_str(), pInfo->xuidInviter, pInfo->dwTitleID);
	else
		m->log().Printf("XInviteGetAcceptedInfo %u -> %u", dwUserIndex, ret);
	return ret;
}

} // namespace xlive::api
