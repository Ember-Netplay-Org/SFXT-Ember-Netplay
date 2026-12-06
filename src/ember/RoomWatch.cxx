// The seats of a room's match, on the room's side (RoomWatch.hxx).
#include "ember/RoomWatch.hxx"

#include "sfxt/Sfxt.hxx"

#include "common/InputDelay.hxx"
#include "common/Localization.hxx"
#include "session/RoomQueries.hxx"
#include "sf4e/sf4e__NetplayFacade.hxx"
#include "sf4e/sf4e__RuntimeSession.hxx"

namespace sfxte::roomwatch {

namespace facade = sf4e::NetplayFacade;

namespace {

// The room's match session carries the datagrams: GGPO reaches the other end through the room's local port for it.
sfxt::netplay::GgpoLink RoomLink(const Endpoints& endpoints, std::size_t remoteSlot) {
	return {endpoints.localPort, {"127.0.0.1", endpoints.remotePorts[remoteSlot]}};
}

std::optional<sfxt::netplay::Seat> WatcherSeatFor(const Endpoints& endpoints, std::string* why) {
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
	return sfxt::netplay::WatcherSeat{RoomLink(endpoints, 0), granted.frames, granted.own};
}

std::optional<sfxt::netplay::Seat> FighterSeatFor(const Endpoints& endpoints, std::string* why) {
	const auto refuse = [why](const char* reason) {
		*why = reason;
		return std::nullopt;
	};
	const std::size_t slot = endpoints.localSlot;
	if (endpoints.participantCount < kFighterSlots || !endpoints.remotePorts[1 - slot]) {
		sfxt::Log("netplay: slot %zu of %zu, the other fighter's port %u", slot, endpoints.participantCount, endpoints.remotePorts[1 - slot]);
		return refuse("not a match of two fighters this copy plays in");
	}
	const auto& netplay = ember::RuntimeSession::netplay;
	if (!netplay) return refuse("no session client");
	const int delay = netplay->client._matchData.inputDelay[slot];
	if (delay > sf4e::InputDelayWireCeiling) return refuse("the room granted a delay past the wire's ceiling");
	if (!facade::BindRuntimeInput(static_cast<int>(slot))) return refuse("this copy's pad could not be bound to its side");
	sfxt::netplay::FighterSeat seat;
	seat.side = static_cast<int>(slot);
	seat.inputDelay = delay;
	seat.link = RoomLink(endpoints, 1 - slot);
	if (seat.side == 0) {
		for (std::size_t watcher = kFighterSlots; watcher < endpoints.participantCount; ++watcher) {
			if (endpoints.remotePorts[watcher]) seat.watchers.push_back({watcher, "127.0.0.1", endpoints.remotePorts[watcher]});
			else sfxt::Log("netplay: the watcher in slot %zu has no link yet; it sits this game out", watcher);
		}
		seat.watcherSyncDeadlineMs = netplay->client.SpectatorSyncDeadlineMs();
	}
	return seat;
}

} // namespace

std::optional<sfxt::netplay::Seat> SeatFor(const Endpoints& endpoints, std::string* why) {
	return endpoints.localSlot >= kFighterSlots ? WatcherSeatFor(endpoints, why) : FighterSeatFor(endpoints, why);
}

void EndDroppedLinks(sfxt::battle::NetplayBattle& battle) {
	for (const std::size_t slot : battle.TakeDroppedWatchers()) facade::EndRuntimeSpectatorStream(slot);
}

void NoteStreamLoss(const sfxt::netplay::RollbackSession& session, bool resultSeen, bool& told) {
	if (!session.Failed() || told) return;
	told = true;
	const std::string why(session.FailureReason());
	sfxt::Log("netplay: the watched stream ended: %s", why.c_str());
	if (resultSeen || facade::IsRuntimeMatchEndCommitted()) return;
	facade::NotifyRuntimeSpectatorStreamFailed();
	facade::PushAlert(sf4e::loc::T("runtime.spectator_stream_lost"), sf4e::NoticeSeverity::Error);
}

} // namespace sfxte::roomwatch
