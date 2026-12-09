#include "ember/SfxtDesyncReporter.hxx"

#include "battle/NetplayBattle.hxx"
#include "ember/SfxtDesyncReport.hxx"
#include "ember/SfxtGame.hxx"
#include "game/VersusLaunch.hxx"
#include "sfxt/Sfxt.hxx"

#include "platform/DesyncWriter.hxx"
#include "session/RoomQueries.hxx"
#include "session/sf4e__SessionClient.hxx"

#include "SfxtBuildIdentity.hxx"
#include "Version.hxx"

#include <windows.h>

#include <string>

namespace sfxte {

namespace {

namespace spool = sf4e::reports::desync;

desync::FighterFacts FighterOf(const sfxt::game::LaunchFighter& fighter) {
	return {std::string(fighter.code.data()), fighter.costume, fighter.colour, fighter.gems};
}

// Both teams and the stage as this copy launched the room's match.
void LaunchFacts(desync::Facts& facts, const sfxt::game::BattleLaunch& launch) {
	facts.teamsKnown = true;
	for (std::size_t side = 0; side < 2; ++side)
		facts.teams[side] = {FighterOf(launch.teams[side].point), FighterOf(launch.teams[side].partner)};
	facts.stage = std::string(launch.stage.data());
	if (!launch.floors.AllFloors()) facts.stage += " floor " + std::to_string(launch.floors.StartingFloor());
}

// The room's match at the table this copy sits at: both players' copies name the same epoch, table, generation and
// game of the set.
void RoomFacts(desync::Facts& facts, const sf4e::room::Snapshot& room) {
	const sf4e::room::Table* table = sf4e::room::LocalTable(room);
	if (!room.roomEpoch || !table) return;
	facts.roomEpoch = room.roomEpoch;
	facts.table = table->id;
	facts.generation = table->matchGeneration;
	facts.game = table->score[0] + table->score[1] + 1;
}

desync::Facts Gather(const DesyncSite& site, int frame, std::uint64_t local, std::uint64_t remote) {
	desync::Facts facts;
	facts.seen = site.seen;
	facts.seat = site.battle.LocalSeat();
	RoomFacts(facts, site.client.GetRoomSnapshot());
	facts.round = site.battle.Round().value_or(0);
	if (site.launched) LaunchFacts(facts, *site.launched);
	const sfxt::netplay::RollbackSession& session = site.battle.Session();
	facts.frame = frame;
	facts.local = local;
	facts.remote = remote;
	facts.confirmed = session.LastConfirmedFrame();
	facts.delay = session.LinkState().appliedDelay;
	facts.rollbacks = session.GetStats().rollbacks;
	facts.deepestRollback = session.GetStats().deepest;
	if (const std::string* build = ReadBuildId()) facts.matchBuild = *build;
	return facts;
}

// The library's writer, for the process: its thread may still be waiting as the game exits.
spool::DesyncWriter& Writer() {
	static spool::DesyncWriter* writer = new spool::DesyncWriter(
		{SFXT_EMBER_VERSION, SF4E_SOURCE_REVISION, sfxt::LogPath(), [] { sfxt::FlushLog(); },
		 [](const std::string& line) { sfxt::Log("%s", line.c_str()); }});
	return *writer;
}

} // namespace

void ReportDesync(const DesyncSite& site, int frame, std::uint64_t local, std::uint64_t remote) {
	desync::Facts facts = Gather(site, frame, local, remote);
	spool::Found found;
	found.seen = facts.seen;
	found.match = desync::MatchId(facts);
	found.tag = std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(frame);
	found.comment = [facts = std::move(facts)](std::string_view buildId) { return desync::Comment(facts, buildId); };
	Writer().Submit(std::move(found));
}

} // namespace sfxte
