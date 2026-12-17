// P1's streams to the room's watchers (WatcherStreams.hxx).

#include "WatcherStreams.hxx"

#include "GgpoDisconnectTolerance.hxx"

#include <cstdio>
#include <map>

// A spectator's link is given no less silence than a fighter's link
// (GgpoDisconnectTolerance::TimeoutMs; SF4's fSystem checks the same).
static_assert(sf4e::SpectatorPolicy::BehindToleranceMs >= sf4e::GgpoDisconnectTolerance::TimeoutMs,
	"a spectator's link is given no less silence than a fighter's link");

namespace sfxt::netplay {

std::size_t WatcherStreams::Add(GGPOSession* session, const std::vector<Watcher>& watchers, std::uint64_t syncDeadlineMs,
	std::uint64_t nowMs, const LogSink& log)
{
	std::vector<int> added;
	std::map<int, std::size_t> slots;
	for (const Watcher& watcher : watchers) {
		GGPOPlayer player{};
		player.size = sizeof(player);
		player.type = GGPO_PLAYERTYPE_SPECTATOR;
		player.player_num = static_cast<int>(watcher.slot) + 1;
		std::snprintf(player.u.remote.ip_address, sizeof(player.u.remote.ip_address), "%s", watcher.host.c_str());
		player.u.remote.port = watcher.port;
		GGPOPlayerHandle handle = GGPO_INVALID_HANDLE;
		const GGPOErrorCode result = ggpo_add_player(session, &player, &handle);
		if (result != GGPO_OK || handle == GGPO_INVALID_HANDLE) {
			Logf(log, "session: the watcher in slot %zu (port %u) could not be added (%d); it sits this game out", watcher.slot,
				watcher.port, static_cast<int>(result));
			continue;
		}
		added.push_back(handle);
		slots[handle] = watcher.slot;
		handles_.insert(handle);
	}
	policy_.Start(nowMs, added, syncDeadlineMs);
	links_.Start(std::move(slots));
	return added.size();
}

bool WatcherStreams::OnSynchronized(GGPOPlayerHandle handle, std::uint64_t nowMs, const LogSink& log)
{
	if (!Owns(handle)) {
		// A fighter: the watchers' wait for synchronization starts now.
		policy_.OnFighterSynchronized(nowMs);
		return false;
	}
	policy_.OnSynchronized(handle);
	Logf(log, "session: the watcher with handle %d is synchronized", handle);
	return true;
}

bool WatcherStreams::OnDisconnected(GGPOPlayerHandle handle, const LogSink& log)
{
	if (!Owns(handle)) return false;
	policy_.OnDisconnected(handle);
	links_.Dropped(handle);
	handles_.erase(handle);
	Logf(log, "session: the watcher with handle %d is gone; the fight goes on", handle);
	return true;
}

void WatcherStreams::Poll(GGPOSession* session, std::uint64_t nowMs, const LogSink& log)
{
	if (!policy_.Count()) return;
	for (const int handle : policy_.SyncOverdue(nowMs)) Drop(session, handle, "not synchronized in time", log);
	if (!policy_.SampleDue(nowMs)) return;
	for (const int handle : policy_.Handles()) {
		GGPONetworkStats stats{};
		if (!GGPO_SUCCEEDED(ggpo_get_network_stats(session, handle, &stats))) continue;
		if (policy_.Sample(handle, stats.network.send_queue_len, stats.network.ping)) Drop(session, handle, "too far behind", log);
	}
}

void WatcherStreams::Drop(GGPOSession* session, GGPOPlayerHandle handle, const char* why, const LogSink& log)
{
	GGPONetworkStats stats{};
	ggpo_get_network_stats(session, handle, &stats);
	Logf(log, "session: dropping the watcher with handle %d (%s; ping %d ms, %d frames unacknowledged)", handle, why,
		stats.network.ping, stats.network.send_queue_len);
	// GGPO raises the drop's DISCONNECTED event at once, which OnDisconnected notes; one already gone answers
	// PLAYER_DISCONNECTED, and is noted here.
	const GGPOErrorCode result = ggpo_disconnect_player(session, handle);
	if (!GGPO_SUCCEEDED(result) && result != GGPO_ERRORCODE_PLAYER_DISCONNECTED) {
		Logf(log, "session: the watcher with handle %d could not be dropped (%d)", handle, static_cast<int>(result));
	}
	links_.Dropped(handle);
	handles_.erase(handle);
}

} // namespace sfxt::netplay
