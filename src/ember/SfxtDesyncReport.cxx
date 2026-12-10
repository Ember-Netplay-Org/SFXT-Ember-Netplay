#include "ember/SfxtDesyncReport.hxx"

#include <algorithm>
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
	const std::string side = facts.seat.empty() ? "seat not known" : facts.seat;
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
	text += PartsLine(facts.parts) + "\n";
	text += "Input delay " + std::to_string(facts.delay) + "; " + std::to_string(facts.rollbacks) + " rollbacks, the deepest " +
	        std::to_string(facts.deepestRollback) + " frames\n";
	text += "Match build " + facts.matchBuild + "\n";
	text += "Both players' sfxt.log tails hold their checkpoint lines; pair this report with the other player's by its title.";
	return shared::FitComment(std::move(text));
}

std::string PartsLine(const PartsFacts& parts) {
	using Outcome = sfxt::netplay::PartsCompared::Outcome;
	const std::string line = "Parts that differ: ";
	switch (parts.outcome) {
	case Outcome::Compared: {
		std::string names;
		for (const PartFacts& part : parts.parts) {
			if (part.Differs()) names += (names.empty() ? "" : ", ") + part.name;
		}
		return line + (names.empty() ? "none; every part's sum is equal, only the hash differs" : names);
	}
	case Outcome::NoneHere: return line + "not known; this copy kept no part sums for the checkpoint";
	case Outcome::NoneThere: return line + "not known; the other copy sent no part sums";
	case Outcome::OtherLists:
		return line + "not known; the copies list " + std::to_string(parts.here) + " and " + std::to_string(parts.there) + " parts";
	}
	return line + "not known";
}

std::string PartsDetail(int frame, const PartsFacts& parts) {
	if (parts.outcome != sfxt::netplay::PartsCompared::Outcome::Compared) return {};
	std::string text = "Part sums at checkpoint " + std::to_string(frame) + ", here and at the other copy:\n";
	for (const PartFacts& part : parts.parts) {
		char sums[24];
		std::snprintf(sums, sizeof sums, "%08x %08x ", static_cast<unsigned>(part.here), static_cast<unsigned>(part.there));
		text += sums + part.name + (part.Differs() ? " (differs)\n" : "\n");
	}
	return text;
}

std::string BytesDetail(int frame, const PartsFacts& parts, const BytesFacts& bytes) {
	const bool differ = std::any_of(parts.parts.begin(), parts.parts.end(), [](const PartFacts& part) { return part.Differs(); });
	if (!differ) return {};
	const std::string checkpoint = std::to_string(frame);
	if (!bytes.kept) return "\nHashed bytes of the parts that differ: not kept; checkpoint " + checkpoint + "'s save was gone here\n";
	std::string text = "\nHashed bytes of the parts that differ at checkpoint " + checkpoint +
	                   ", this copy's (tools/desyncpair.py pairs them with the other player's report):\n";
	text += "# sfxt state dump: frame " + checkpoint + ", peers\n";
	text += bytes.lines;
	std::string missing;
	if (bytes.unkept)
		missing += std::to_string(bytes.unkept) + (bytes.unkept == 1 ? " part" : " parts") + " kept no bytes" +
		           (bytes.cut ? " (past the save's room)" : "");
	if (bytes.left)
		missing += (missing.empty() ? "" : "; ") + std::to_string(bytes.left) + (bytes.left == 1 ? " part" : " parts") +
		           " left out, past the report's room";
	if (!missing.empty()) text += "(" + missing + ")\n";
	return text;
}

} // namespace sfxte::desync
