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

bool StreamFits(int machines)
{
	// Require the matching GGPO DLL on both ends of the stream.
	return machines * static_cast<int>(sizeof(SfxtInput)) <= ggpo_spectator_input_capacity();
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
			if (fighter.machines < kMinMachines || fighter.machines > kMaxMachines)
				return "a fighter's seat of " + std::to_string(fighter.machines) + " machines (expected 2 to 4)";
			if (fighter.player < 0 || fighter.player >= fighter.machines)
				return "a fighter's seat as player " + std::to_string(fighter.player + 1) + " of " + std::to_string(fighter.machines);
			if (fighter.inputDelay < 0 || fighter.inputDelay > sf4e::InputDelayWireCeiling) return "input delay out of range";
			for (int p = 0; p < fighter.machines; ++p)
				if (p != fighter.player && !Usable(fighter.peers[static_cast<std::size_t>(p)]))
					return "player " + std::to_string(p + 1) + " has no usable address";
			if (!fighter.watchers.empty() && !StreamFits(fighter.machines)) return "the spectator stream exceeds GGPO capacity";
			return WatchersRefusal(fighter.watchers);
		},
		[](const WatcherSeat& watcher) -> std::optional<std::string> {
			if (watcher.machines < kMinMachines || watcher.machines > kMaxMachines) return "invalid spectator stream width";
			if (!StreamFits(watcher.machines)) return "the spectator stream exceeds GGPO capacity";
			if (!Usable(watcher.link.remote)) return "P1's stream has no usable address";
			return std::nullopt;
		},
		[](const SyncTestSeat& synctest) -> std::optional<std::string> {
			if (synctest.distance < 1) return "a synctest needs a distance of at least one frame";
			return std::nullopt;
		},
		[](const ReplaySeat& replay) -> std::optional<std::string> {
			if (replay.frames.empty()) return "a replay with no frames";
			if (replay.late.frames < 0 || replay.late.frames > GGPO_MAX_PREDICTION_FRAMES)
				return "a late side's inputs come 0 to " + std::to_string(GGPO_MAX_PREDICTION_FRAMES) + " frames late";
			if (replay.late.side < 0 || replay.late.side >= kMinMachines) return "a late side is P1 or P2";
			if (replay.late.frames > 0 && replay.frames.front().inputs.machines != kMinMachines) return "a late side plays a 1v1's replay";
			return std::nullopt;
		},
	}, seat);
}

std::string PlayerLabel(int player)
{
	const std::string lead = "P" + std::to_string(player % 2 + 1);
	return player < 2 ? lead : lead + "'s partner";
}

std::string Label(const Seat& seat)
{
	return std::visit(Overloaded{
		[](const FighterSeat& fighter) { return PlayerLabel(fighter.player); },
		[](const WatcherSeat&) { return std::string("a watcher"); },
		[](const SyncTestSeat&) { return std::string("the synctest"); },
		[](const ReplaySeat&) { return std::string("a replay"); },
	}, seat);
}

std::optional<GgpoLink> LinkOf(const Seat& seat)
{
	return std::visit(Overloaded{
		[](const FighterSeat& fighter) -> std::optional<GgpoLink> {
			return GgpoLink{fighter.localPort, fighter.peers[static_cast<std::size_t>(fighter.Across())]};
		},
		[](const WatcherSeat& watcher) -> std::optional<GgpoLink> { return watcher.link; },
		[](const SyncTestSeat&) -> std::optional<GgpoLink> { return std::nullopt; },
		[](const ReplaySeat&) -> std::optional<GgpoLink> { return std::nullopt; },
	}, seat);
}

bool ChangeOneLink(Seat& seat, void (*change)(GgpoLink& link))
{
	if (auto* watcher = std::get_if<WatcherSeat>(&seat)) {
		change(watcher->link);
		return true;
	}
	auto* fighter = std::get_if<FighterSeat>(&seat);
	if (!fighter || fighter->machines != kMinMachines) return false;
	Endpoint& across = fighter->peers[static_cast<std::size_t>(fighter->Across())];
	GgpoLink link{fighter->localPort, across};
	change(link);
	fighter->localPort = link.localPort;
	across = link.remote;
	return true;
}

int MachinesOf(const Seat& seat)
{
	if (const auto* fighter = std::get_if<FighterSeat>(&seat)) return fighter->machines;
	if (const auto* watcher = std::get_if<WatcherSeat>(&seat)) return watcher->machines;
	return kMinMachines;
}

} // namespace sfxt::netplay
