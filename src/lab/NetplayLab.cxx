#include "lab/NetplayLab.hxx"

#include <utility>

#include "battle/GameBattle.hxx"
#include "battle/NetplayBattle.hxx"
#include "battle/SaveWatch.hxx"
#include "lab/NetplayBot.hxx"
#include "lab/NetplayCoverage.hxx"
#include "lab/NetplayRecord.hxx"
#include "lab/PresentProbe.hxx"

namespace sfxt::lab {

struct NetplayLab::Parts {
	DevSwitches switches;
	std::filesystem::path dataDir;
	netplay::LogSink log;
	std::unique_ptr<battle::PadSource> bot;
	battle::GameBattle* game = nullptr; // the battle the chain watches, once made
	// Innermost first, so each outer watch is destroyed before the one it passes calls on to.
	std::unique_ptr<battle::SaveWatch> record, probe, coverage;
};

NetplayLab::NetplayLab(DevSwitches switches, std::filesystem::path dataDir, netplay::LogSink log)
	: parts_(std::make_unique<Parts>()) {
	parts_->switches = std::move(switches);
	parts_->dataDir = std::move(dataDir);
	parts_->log = std::move(log);
	if (parts_->switches.netplayBot) parts_->bot = MakeNetplayBot(*parts_->switches.netplayBot);
}

NetplayLab::~NetplayLab() = default;

battle::PadSource* NetplayLab::Bot() const {
	return parts_->bot.get();
}

battle::SaveWatch* NetplayLab::WatchSaves(battle::GameBattle& game) {
	Parts& p = *parts_;
	if (p.game) {
		if (p.game == &game) return p.coverage.get();
		netplay::Logf(p.log, "lab: a second GameBattle asked for the netplay watches: it gets none");
		return nullptr;
	}
	p.game = &game;
	p.record = MakeNetplayRecord(game, p.switches.frameRecord, p.switches.frameDumps, p.dataDir, p.log);
	p.probe = MakePresentProbe(game, p.record.get(), p.switches.presentProbe, p.dataDir, p.log);
	p.coverage = MakeNetplayCoverage(game, p.probe ? p.probe.get() : p.record.get(), p.log);
	return p.coverage.get();
}

} // namespace sfxt::lab
