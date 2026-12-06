#pragma once

// P1's streams to the room's watchers (docs/design/EMBER_SPECTATE.md, "Who streams"), as SF4 Ember and SFV Ember serve them: every
// watcher is one of GGPO's spectator players in P1's session, added after both fighters, and GGPO sends it each frame
// both fighters have confirmed. A watcher never holds the fighters: one not synchronized in time, or too far behind, is
// dropped (the library's sf4e::SpectatorPolicy), and its link's events never reach the fight's gate or end the fight.
// The match slot of each watcher dropped or lost is handed over once (TakeDropped), so the room ends its link and that
// watcher's copy gives up at once.
//
// RollbackSession owns one per session (in its Run, so a Start forgets the last session's) and routes GGPO's events and
// its polls here; everything runs inside the session's GGPO calls, on the game thread. GGPO's own spectator handles
// (spectator-handle-control.patch) name the watchers.

#include "NetplayLog.hxx"

#include "SpectatorPolicy.hxx"

#include <ggponet.h>

#include <cstddef>
#include <cstdint>
#include <set>
#include <string>
#include <vector>

namespace sfxt::netplay {

class WatcherStreams {
public:
	// A watcher of the match: its slot in the room's match (2 and up) and where P1 reaches it.
	struct Watcher {
		std::size_t slot = 0;
		std::string host; // dotted IPv4
		std::uint16_t port = 0;
	};

	// Adds `watchers` to P1's `session` after both fighters; one GGPO refuses sits this game out (logged). The policy's
	// clock starts at `nowMs`. Returns how many were added.
	std::size_t Add(GGPOSession* session, const std::vector<Watcher>& watchers, std::uint64_t syncDeadlineMs,
	                std::uint64_t nowMs, const LogSink& log);

	// GGPO's events, routed here first. Each answers whether the event was a watcher's (and is then done with).
	bool OnSynchronized(GGPOPlayerHandle handle, std::uint64_t nowMs, const LogSink& log);
	bool OnDisconnected(GGPOPlayerHandle handle, const LogSink& log);
	bool Owns(GGPOPlayerHandle handle) const { return handles_.count(handle) != 0; }
	// The fight's session runs: the backlog samples start (after SpectatorPolicy's grace).
	void OnRunning(std::uint64_t nowMs) { policy_.OnRunning(nowMs); }

	// After the session's ggpo_idle: drops the watchers the policy gives up on (ggpo_disconnect_player raises their
	// DISCONNECTED event, which OnDisconnected takes).
	void Poll(GGPOSession* session, std::uint64_t nowMs, const LogSink& log);

	// Watcher streams still served: none dropped, disconnected or gone.
	std::size_t Count() const { return policy_.Count(); }
	// The match slots of the watchers dropped or lost since the last call, each once.
	std::vector<std::size_t> TakeDropped() { return links_.Take(); }

private:
	void Drop(GGPOSession* session, GGPOPlayerHandle handle, const char* why, const LogSink& log);

	sf4e::SpectatorPolicy policy_;
	sf4e::SpectatorLinks links_;
	std::set<GGPOPlayerHandle> handles_;
};

} // namespace sfxt::netplay
