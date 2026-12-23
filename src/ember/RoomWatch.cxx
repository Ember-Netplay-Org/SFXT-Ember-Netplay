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

// The room's match session carries the datagrams: GGPO reaches another slot's end through the helper's port for it on
// this machine.
sfxt::netplay::Endpoint RoomEnd(const Endpoints& endpoints, std::size_t slot) {
	return {"127.0.0.1", endpoints.remotePorts[slot]};
}

std::optional<sfxt::netplay::Seat> WatcherSeatFor(const Endpoints& endpoints, const sf4e::SessionClient& client, std::string* why) {
	if (!endpoints.remotePorts[0]) {
		*why = "P1 has no stream for this watcher (slot " + std::to_string(endpoints.localSlot) + "); it watches the next game";
		if (!facade::IsRuntimeMatchEndCommitted()) facade::PushAlert(sf4e::loc::T("runtime.spectator_stream_lost"), sf4e::NoticeSeverity::Error);
		return std::nullopt;
	}
	const auto& match = client._matchData;
	const sf4e::room::GameDelay granted =
		sf4e::room::WatchedGameDelay(client.GetRoomSnapshot().delayPolicy, match.inputDelay[0], match.inputDelay[1]);
	return sfxt::netplay::WatcherSeat{{endpoints.localPort, RoomEnd(endpoints, 0)}, granted.frames, granted.own, static_cast<int>(match.Fighters())};
}

std::optional<sfxt::netplay::Seat> FighterSeatFor(const Endpoints& endpoints, const sf4e::SessionClient& client, std::string* why) {
	const auto refuse = [why](const char* reason) {
		*why = reason;
		return std::nullopt;
	};
	const auto& match = client._matchData;
	const std::size_t slot = endpoints.localSlot;
	const std::size_t fighters = match.Fighters();
	bool ports = endpoints.participantCount >= fighters;
	for (std::size_t p = 0; ports && p < fighters; ++p) ports = p == slot || endpoints.remotePorts[p];
	if (!ports) {
		sfxt::Log("netplay: slot %zu of %zu participants, a match of %zu fighters, a fighter's port not known", slot,
		          endpoints.participantCount, fighters);
		return refuse("not a match this copy fights in");
	}
	const int delay = match.DelayOf(slot);
	if (delay > sf4e::InputDelayWireCeiling) return refuse("the room granted a delay past the wire's ceiling");
	if (!facade::BindRuntimeInput(static_cast<int>(slot))) return refuse("this copy's pad could not be bound to its side");
	sfxt::netplay::FighterSeat seat;
	seat.player = static_cast<int>(slot);
	seat.machines = static_cast<int>(fighters);
	seat.inputDelay = delay;
	seat.localPort = endpoints.localPort;
	for (std::size_t p = 0; p < fighters; ++p)
		if (p != slot) seat.peers[p] = RoomEnd(endpoints, p);
	if (seat.player == 0) {
		for (std::size_t watcher = fighters; watcher < endpoints.participantCount; ++watcher) {
			if (endpoints.remotePorts[watcher]) seat.watchers.push_back({watcher, "127.0.0.1", endpoints.remotePorts[watcher]});
			else sfxt::Log("netplay: the watcher in slot %zu has no link yet; it sits this game out", watcher);
		}
		seat.watcherSyncDeadlineMs = client.SpectatorSyncDeadlineMs();
	}
	return seat;
}

} // namespace

std::optional<sfxt::netplay::Seat> SeatFor(const Endpoints& endpoints, sfxt::game::Lineup lineup, std::string* why) {
	const auto& netplay = ember::RuntimeSession::netplay;
	if (!netplay) {
		*why = "no session client";
		return std::nullopt;
	}
	const sf4e::SessionClient& client = netplay->client;
	const sfxt::game::LineupSpec& spec = sfxt::game::SpecOf(lineup);
	if (!spec.GrantFits(client._matchData.Fighters(), endpoints.participantCount, endpoints.localSlot)) {
		*why = "the match grant does not fit the launch lineup";
		return std::nullopt;
	}
	return endpoints.localSlot >= client._matchData.Fighters() ? WatcherSeatFor(endpoints, client, why) : FighterSeatFor(endpoints, client, why);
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
