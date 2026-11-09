#include "OnlineBattleLog.hxx"

#include <algorithm>
#include <cstdio>

namespace sfxt::online {

std::array<int, director::kMaxSlots> SlotTypes(const DirectorSample& d) {
	std::array<int, director::kMaxSlots> types;
	for (int i = 0; i < director::kMaxSlots; ++i) {
		const uint32_t bit = 1u << i;
		if (static_cast<uint32_t>(i) >= d.slots) types[i] = -1;
		else if (d.remote & bit) types[i] = 1;
		else if (d.LocalHumans() & bit) types[i] = 0;
		else if (d.local & bit) types[i] = 2;
		else types[i] = -1;
	}
	return types;
}

std::string DirectorSlotsLine(const DirectorSample& d) {
	const auto t = SlotTypes(d);
	char line[128];
	snprintf(line, sizeof line, "e2e: director slots %u types %d,%d,%d,%d local 0x%x online %d spectator %d", d.slots, t[0], t[1], t[2],
	         t[3], d.LocalHumans(), d.online ? 1 : 0, d.spectator ? 1 : 0);
	return line;
}

Roles BattleRoles(const std::vector<Member>& members, int selfSeat, bool selfSpectates) {
	Roles roles;
	for (const Member& m : members) {
		if (!m.up) continue;
		++roles.members;
		if (selfSeat < 0) continue;
		(m.seat == selfSeat && selfSpectates ? roles.spectators : roles.machines).push_back(m.seat);
	}
	std::sort(roles.machines.begin(), roles.machines.end());
	return roles;
}

std::string SeatList(const std::vector<int>& seats) {
	if (seats.empty()) return "-";
	std::string text;
	for (int s : seats) {
		if (!text.empty()) text += ',';
		text += std::to_string(s);
	}
	return text;
}

int Winner(int roundsA, int roundsB) { return roundsA == roundsB ? -1 : roundsA > roundsB ? 0 : 1; }

std::string BattleStartLine(int battle, const Roles& roles, int delay, const char* netcode) {
	return "e2e: battle " + std::to_string(battle) + " start: members " + std::to_string(roles.members) + " machines " +
	       SeatList(roles.machines) + " spectators " + SeatList(roles.spectators) + " delay " + std::to_string(delay) + " netcode " +
	       netcode;
}

std::string BattleOverLine(int battle, int frames, int roundsA, int roundsB) {
	char line[128];
	snprintf(line, sizeof line, "e2e: battle %d over: frames %d rounds %d-%d winner %d", battle, frames, roundsA, roundsB,
	         Winner(roundsA, roundsB));
	return line;
}

std::string BattleSummaryLine(int battle, const BattleCounters& c) {
	char line[256];
	snprintf(line, sizeof line,
	         "e2e: battle %d summary {\"rollbacks\":%d,\"deepest\":%d,\"replayed\":%d,\"held\":%d,\"refused\":0,\"finals\":%d,"
	         "\"desync\":-1,\"slowest_ms\":%.1f,\"ch3_inputs\":-1}",
	         battle, c.rollbacks, c.deepest, c.replayed, c.held, c.finals, c.slowestMs);
	return line;
}

std::string GgpoSummaryLine(int battle, const GgpoTotals& g, double slowestMs) {
	char line[256];
	snprintf(line, sizeof line,
	         "e2e: battle %d summary {\"rollbacks\":%d,\"deepest\":%d,\"replayed\":%d,\"held\":%d,\"refused\":%d,\"finals\":%d,"
	         "\"desync\":%d,\"slowest_ms\":%.1f,\"ch3_inputs\":-1}",
	         battle, g.rollbacks, g.deepest, g.replayed, g.held, g.refused, g.finals, g.desync, slowestMs);
	return line;
}

std::string NativeChecksumLine(uint32_t key, uint32_t frame, uint32_t checksum) {
	char line[80];
	snprintf(line, sizeof line, "net: native round %u frame %u checksum %08x", key, frame, checksum);
	return line;
}

bool ComponentSpan(const uint32_t* table, int n, int k, uint32_t base, uint32_t size, uint32_t& begin, uint32_t& end) {
	if (k < 0 || k >= n || !table[k] || table[k] < base || table[k] - base > size) return false;
	uint32_t next = base + size;
	for (int i = k + 1; i < n; ++i) // the next component the fighter has
		if (table[i]) {
			next = table[i];
			break;
		}
	if (next < table[k] || next - base > size) return false;
	begin = table[k] - base;
	end = next - base;
	return true;
}
void BattleTracker::StartRound(uint32_t key) {
	round_ = {};
	round_.key = key;
}

void BattleTracker::EndRound(Lines& out) {
	char line[160];
	snprintf(line, sizeof line, "input: round %u over: frames %d held %d rollbacks %d deepest %d back jumps %d", round_.key,
	         round_.frames, round_.held, round_.rollbacks, round_.deepest, round_.jumpsBack);
	out.push_back(line);
}

void BattleTracker::Watch(const char* name, int field, uint32_t from, uint32_t to, uint32_t frame, Lines& out) {
	if (from == to) return;
	const std::array<uint32_t, 3> change{static_cast<uint32_t>(field), from, to};
	if (std::find(round_.logged.begin(), round_.logged.end(), change) != round_.logged.end()) return;
	round_.logged.push_back(change);
	char line[128];
	snprintf(line, sizeof line, "input: round %u %s %u -> %u at frame %u", round_.key, name, from, to, frame);
	out.push_back(line);
}

void BattleTracker::Step(const DirectorSample& before, const DirectorSample& after, double ms, Lines& out) {
	if (!started_) {
		started_ = true;
		last_ = before;
		StartRound(before.key);
	}
	auto watch = [&](const DirectorSample& from, const DirectorSample& to) {
		Watch("mode", 0, from.mode, to.mode, to.frame, out);
		Watch("rollback request", 1, from.rollbackRequest, to.rollbackRequest, to.frame, out);
		Watch("fight", 2, from.fighting, to.fighting, to.frame, out);
	};
	// Between two updates the director can change too (a message outside the step): that belongs to before's round.
	if (before.key != round_.key) {
		EndRound(out);
		StartRound(before.key);
	}
	watch(last_, before);

	counters_.slowestMs = (std::max)(counters_.slowestMs, ms);
	const bool sameRound = after.key == before.key;
	const uint32_t back = sameRound && after.frame < before.frame ? before.frame - after.frame : 0;
	// The request may be raised and served inside one update; a frame that went back shows it anyway.
	const DirectorSample* raised = !last_.rollbackRequest && before.rollbackRequest  ? &before
	                               : !before.rollbackRequest && after.rollbackRequest ? &after
	                                                                                  : nullptr;
	if (raised || back) {
		const int depth = static_cast<int>((std::max)(raised ? raised->rollbackCount : 0u, back));
		++counters_.rollbacks;
		++round_.rollbacks;
		counters_.deepest = (std::max)(counters_.deepest, depth);
		round_.deepest = (std::max)(round_.deepest, depth);
		counters_.replayed += depth;
		if (back) ++round_.jumpsBack;
	} else if (!sameRound || after.frame != before.frame) {
		++counters_.frames;
		++round_.frames;
	} else if (before.fighting && after.fighting) {
		++counters_.held;
		++round_.held;
	}

	if (!sameRound) {
		EndRound(out);
		StartRound(after.key);
	}
	watch(before, after);
	last_ = after;
}

bool BattleTracker::ChecksumDue(const DirectorSample& after) const {
	if (!after.frame || after.frame % kChecksumEvery) return false;
	// Mode 2 runs ahead of the inputs it has: a frame at or past D+0x60 was simulated on predictions.
	if (after.mode == 2 && after.frame >= after.confirmed) return false;
	return !checksummed_ || after.key != checksumKey_ || after.frame != checksumFrame_;
}

std::string BattleTracker::Checksum(const DirectorSample& after, uint32_t checksum) {
	checksummed_ = true;
	checksumKey_ = after.key;
	checksumFrame_ = after.frame;
	++counters_.finals;
	return NativeChecksumLine(after.key, after.frame, checksum);
}

void BattleTracker::Finish(Lines& out) {
	if (started_) EndRound(out);
}

} // namespace sfxt::online
