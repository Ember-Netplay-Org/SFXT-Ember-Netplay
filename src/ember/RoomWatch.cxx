// The watchers of a room's match, on the room's side (RoomWatch.hxx).
#include "ember/RoomWatch.hxx"

#include "sfxt/Sfxt.hxx"

#include "common/Localization.hxx"
#include "session/RoomQueries.hxx"
#include "sf4e/sf4e__NetplayFacade.hxx"
#include "sf4e/sf4e__RuntimeSession.hxx"

namespace sfxte::roomwatch {

namespace facade = sf4e::NetplayFacade;

std::optional<sfxt::battle::SessionPlan> WatchPlan(const Endpoints& endpoints, WatchedDelay& delay, std::string* why) {
	const auto& netplay = ember::RuntimeSession::netplay;
	if (!netplay) {
		*why = "no session client";
		return std::nullopt;
	}
	if (!endpoints.remotePorts[0]) {
		*why = "P1 has no stream for this watcher (slot " + std::to_string(endpoints.localSlot) + "); it watches the next game";
		if (!facade::IsRuntimeMatchEndCommitted()) facade::PushAlert(sf4e::loc::T("runtime.spectator_stream_lost"), sf4e::NoticeSeverity::Error);
		return std::nullopt;
	}
	const auto& match = netplay->client._matchData;
	const sf4e::room::GameDelay granted =
		sf4e::room::WatchedGameDelay(netplay->client.GetRoomSnapshot().delayPolicy, match.inputDelay[0], match.inputDelay[1]);
	delay = {granted.frames, granted.own};
	sfxt::battle::SessionPlan plan;
	plan.watching = true;
	plan.localPort = endpoints.localPort;
	plan.remote = {"127.0.0.1", endpoints.remotePorts[0]}; // the room's match session carries the datagrams
	return plan;
}

void AddWatchers(const Endpoints& endpoints, sfxt::battle::SessionPlan& plan) {
	const auto& netplay = ember::RuntimeSession::netplay;
	if (plan.localSide != 0 || !netplay) return;
	for (std::size_t slot = kFighterSlots; slot < endpoints.participantCount; ++slot) {
		if (endpoints.remotePorts[slot]) plan.watchers.push_back({slot, "127.0.0.1", endpoints.remotePorts[slot]});
		else sfxt::Log("netplay: the watcher in slot %zu has no link yet; it sits this game out", slot);
	}
	plan.watcherSyncDeadlineMs = netplay->client.SpectatorSyncDeadlineMs();
}

void EndDroppedLinks(sfxt::battle::NetplayBattle& battle) {
	for (const std::size_t slot : battle.TakeDroppedWatchers()) facade::EndRuntimeSpectatorStream(slot);
}

void NoteStreamLoss(const sfxt::netplay::RollbackSession& session, bool resultSeen, bool& told) {
	if (!session.Watching() || !session.Failed() || told) return;
	told = true;
	const std::string why(session.FailureReason());
	sfxt::Log("netplay: the watched stream ended: %s", why.c_str());
	if (resultSeen || facade::IsRuntimeMatchEndCommitted()) return;
	facade::NotifyRuntimeSpectatorStreamFailed();
	facade::PushAlert(sf4e::loc::T("runtime.spectator_stream_lost"), sf4e::NoticeSeverity::Error);
}

} // namespace sfxte::roomwatch
