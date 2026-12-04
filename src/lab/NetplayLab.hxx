#pragma once

// What a lab build lends a room's netplay match, owned in one place: the sidecar's composition root makes one per process
// from the developer switches (lab/LabOptions.hxx, DevSwitches). It holds this machine's side played by a bot
// (SFXT_NETPLAY_BOT, lab/NetplayBot) and the watch over the battle's saves, a chain made once for the process's
// GameBattle: the coverage line (always, lab/NetplayCoverage), then the present probe (SFXT_PRESENT_PROBE,
// lab/PresentProbe), then the frame record (SFXT_LAB_FRAMES, lab/NetplayRecord); each passes every call on to the next.
// Declared apart from those modules so the sidecar sees none of the core's headers. Game thread only.

#include <filesystem>
#include <memory>

#include "lab/LabOptions.hxx"
#include "netplay/NetplayLog.hxx"

namespace sfxt::battle {
class GameBattle;
class PadSource;
class SaveWatch;
} // namespace sfxt::battle

namespace sfxt::lab {

class NetplayLab {
public:
	NetplayLab(DevSwitches switches, std::filesystem::path dataDir, netplay::LogSink log);
	~NetplayLab();
	NetplayLab(const NetplayLab&) = delete;
	NetplayLab& operator=(const NetplayLab&) = delete;

	// The bot for this machine's side, null without SFXT_NETPLAY_BOT.
	battle::PadSource* Bot() const;
	// The chain over `game`'s saves, made at the first call. A process has one GameBattle: a call for another is refused
	// (null, logged).
	battle::SaveWatch* WatchSaves(battle::GameBattle& game);

private:
	struct Parts;
	std::unique_ptr<Parts> parts_;
};

} // namespace sfxt::lab
