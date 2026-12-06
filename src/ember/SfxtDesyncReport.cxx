#include "ember/SfxtDesyncReport.hxx"

#include <cstdio>

namespace sfxte::desync {

namespace {

namespace shared = sf4e::reports::desync;

std::string Hex16(std::uint64_t value) {
	char text[17];
	std::snprintf(text, sizeof text, "%016llx", static_cast<unsigned long long>(value));
	return text;
}

std::string Gems(const std::array<std::uint16_t, 5>& gems) {
	std::string text;
	for (const std::uint16_t gem : gems) {
		if (gem == 0xFFFF) continue;
		text += (text.empty() ? "" : " ") + std::to_string(gem);
	}
	return text.empty() ? "none" : text;
}

std::string FighterLine(const FighterFacts& fighter) {
	return fighter.code + " costume " + std::to_string(fighter.costume) + " colour " + std::to_string(fighter.colour) + ", gems " +
	       Gems(fighter.gems);
}

std::string CopyLine(const Facts& facts) {
	const std::string side = facts.side == 0 ? "P1" : facts.side == 1 ? "P2" : "side not known";
	if (facts.seen == shared::Seen::Test) return "This copy: " + side + "; a developer's forced desync (SFXT_DEV_DESYNC), not a field report";
	if (facts.seen == shared::Seen::Watcher) return "This copy: a watcher; its view went on (a watcher's mismatch is a diagnostic only)";
	return "This copy: " + side;
}

} // namespace

std::string MatchId(const Facts& facts) {
	if (!facts.roomEpoch) return "unknown";
	return Hex16(facts.roomEpoch) + "-" + std::to_string(facts.table) + "-" + std::to_string(facts.generation) + "." +
	       std::to_string(facts.game) + "." + std::to_string(facts.round);
}

std::string Comment(const Facts& facts, std::string_view buildId) {
	std::string text = shared::Title("SFxT", facts.seen, buildId, MatchId(facts)) + "\n";
	text += facts.roomEpoch ? "Room " + Hex16(facts.roomEpoch) + ", table " + std::to_string(facts.table) + ", match " +
	                              std::to_string(facts.generation) + ", game " + std::to_string(facts.game) + " of the set, round " +
	                              std::to_string(facts.round) + "\n"
	                        : std::string("Room not known\n");
	text += CopyLine(facts) + "\n";
	if (facts.teamsKnown) {
		for (int side = 0; side < 2; ++side) {
			const TeamFacts& team = facts.teams[static_cast<std::size_t>(side)];
			text += (side ? "P2: " : "P1: ") + FighterLine(team.point) + "; partner " + FighterLine(team.partner) + "\n";
		}
	} else {
		text += "Teams not known\n";
	}
	text += "Stage: " + (facts.stage.empty() ? std::string("not known") : facts.stage) + "\n";
	text += "Checkpoint " + std::to_string(facts.frame) + ": " + Hex16(facts.local) + " here, " + Hex16(facts.remote) +
	        (facts.seen == shared::Seen::Watcher ? " at a fighter" : " at the other player") + "; confirmed to " +
	        std::to_string(facts.confirmed) + "\n";
	text += "Input delay " + std::to_string(facts.delay) + "; " + std::to_string(facts.rollbacks) + " rollbacks, the deepest " +
	        std::to_string(facts.deepestRollback) + " frames\n";
	text += "Match build " + facts.matchBuild + "\n";
	text += "Both players' sfxt.log tails hold their checkpoint lines; pair this report with the other player's by its title.";
	return shared::FitComment(std::move(text));
}

} // namespace sfxte::desync
