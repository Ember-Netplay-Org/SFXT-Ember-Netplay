// Who this machine is in a session (SessionSeat.hxx).

#include "SessionSeat.hxx"

#include "InputDelay.hxx"

#include <ggponet.h>

namespace sfxt::netplay {

namespace {

bool Usable(const Endpoint& endpoint)
{
	return endpoint.port != 0 && !endpoint.host.empty() && endpoint.host.size() < sizeof(GGPOPlayer{}.u.remote.ip_address);
}

std::optional<std::string> WatchersRefusal(const std::vector<WatcherStreams::Watcher>& watchers)
{
	for (const WatcherStreams::Watcher& watcher : watchers) {
		if (!Usable({watcher.host, watcher.port})) return "the watcher in slot " + std::to_string(watcher.slot) + " has no usable address";
	}
	return std::nullopt;
}

template <class... Ts> struct Overloaded : Ts... { using Ts::operator()...; };

} // namespace

std::optional<std::string> Refusal(const Seat& seat)
{
	return std::visit(Overloaded{
		[](const FighterSeat& fighter) -> std::optional<std::string> {
			if (fighter.side != 0 && fighter.side != 1) return "a fighter's seat with local side " + std::to_string(fighter.side) + " (0 or 1)";
			if (fighter.inputDelay < 0 || fighter.inputDelay > sf4e::InputDelayWireCeiling) return "input delay out of range";
			if (!Usable(fighter.link.remote)) return "player " + std::to_string(2 - fighter.side) + " has no usable address";
			return WatchersRefusal(fighter.watchers);
		},
		[](const WatcherSeat& watcher) -> std::optional<std::string> {
			if (!Usable(watcher.link.remote)) return "P1's stream has no usable address";
			return std::nullopt;
		},
		[](const SyncTestSeat& synctest) -> std::optional<std::string> {
			if (synctest.distance < 1) return "a synctest needs a distance of at least one frame";
			return std::nullopt;
		},
		[](const ReplaySeat& replay) -> std::optional<std::string> {
			if (replay.frames.empty()) return "a replay with no frames";
			return std::nullopt;
		},
	}, seat);
}

std::string Label(const Seat& seat)
{
	return std::visit(Overloaded{
		[](const FighterSeat& fighter) { return "P" + std::to_string(fighter.side + 1); },
		[](const WatcherSeat&) { return std::string("a watcher"); },
		[](const SyncTestSeat&) { return std::string("the synctest"); },
		[](const ReplaySeat&) { return std::string("a replay"); },
	}, seat);
}

GgpoLink* LinkOf(Seat& seat)
{
	return std::visit(Overloaded{
		[](FighterSeat& fighter) -> GgpoLink* { return &fighter.link; },
		[](WatcherSeat& watcher) -> GgpoLink* { return &watcher.link; },
		[](SyncTestSeat&) -> GgpoLink* { return nullptr; },
		[](ReplaySeat&) -> GgpoLink* { return nullptr; },
	}, seat);
}

} // namespace sfxt::netplay
