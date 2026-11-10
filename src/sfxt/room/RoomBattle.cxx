#include "RoomBattle.hxx"

#include <algorithm>
#include <utility>

namespace sfxt::room {
namespace {

std::string Id(std::uint32_t match) { return std::to_string(match); }

} // namespace

int SideOfSlot(int slot, int side0Slots) { return slot < side0Slots ? 0 : 1; }

int Side0Slots(std::uint32_t slots, const std::array<std::uint32_t, 4>* matchup) {
	int count = 0;
	for (std::uint32_t s = slots; s; s &= s - 1) ++count;
	if (matchup) {
		const int side0 = ((*matchup)[0] != kNoLobbyPlayer) + ((*matchup)[1] != kNoLobbyPlayer);
		const int side1 = ((*matchup)[2] != kNoLobbyPlayer) + ((*matchup)[3] != kNoLobbyPlayer);
		if (side0 && side1 && side0 + side1 == count) return side0;
	}
	if (count == 2) return 1;
	if (count == 4) return 2;
	return 0;
}

std::array<int, kSlots> LobbySeatsOf(const Match& match) {
	if (match.rules.mode == Mode::Pairs) return {match.slots[0].member, match.slots[1].member, match.slots[2].member, match.slots[3].member};
	return {match.slots[0].member, kNoMember, match.slots[2].member, kNoMember};
}

namespace {

const char* OutcomeText(Outcome outcome) {
	switch (outcome) {
	case Outcome::Side1: return "side 1 won";
	case Outcome::Side2: return "side 2 won";
	case Outcome::Draw: return "a draw";
	case Outcome::Abandoned: return "abandoned";
	case Outcome::Failed: return "failed";
	}
	return "?";
}

} // namespace

BattleRole RoomBattle::Role() const {
	if (!match_ || self_ == kNoMember) return BattleRole::None;
	if (match_->Fights(self_)) return BattleRole::Fighter;
	return match_->Watches(self_) ? BattleRole::Watcher : BattleRole::None;
}

std::vector<int> RoomBattle::Members() const {
	std::vector<int> members;
	if (!match_) return members;
	for (const SlotPlay& slot : match_->slots)
		if (slot.member != kNoMember && std::find(members.begin(), members.end(), slot.member) == members.end()) members.push_back(slot.member);
	for (int member : match_->spectators)
		if (std::find(members.begin(), members.end(), member) == members.end()) members.push_back(member);
	for (int member : roomMembers_)
		if (std::find(members.begin(), members.end(), member) == members.end()) members.push_back(member);
	std::sort(members.begin(), members.end());
	return members;
}

std::vector<Fighter> RoomBattle::OwnPicks() const {
	std::vector<Fighter> picks;
	if (!match_) return picks;
	for (const SlotPlay& slot : match_->slots)
		if (slot.member == self_ && slot.member != kNoMember) picks.push_back(slot.fighter);
	return picks;
}

bool RoomBattle::AllInLobby() const {
	if (!match_) return false;
	for (int member : Members()) {
		if (member == self_) {
			if (!lobbyOpen_) return false;
		} else if (member < 0 || member >= kMaxMembers || !here_[member]) {
			return false;
		}
	}
	return true;
}

void RoomBattle::OnMatch(const Match& match, std::uint32_t nowMs) {
	if (match_ && match_->id == match.id) return;
	if (match_ && stage_ != Stage::Done) Note("room: match " + Id(match_->id) + " left behind for match " + Id(match.id));
	match_ = match;
	stage_ = Stage::Waiting;
	takenAt_ = nowMs;
	reported_ = false;
	battle_ = 0;
	sideSeat_ = {kNoMember, kNoMember};
	const BattleRole role = Role();
	std::string fighters;
	for (const Machine& m : match.machines) fighters += (fighters.empty() ? "" : ",") + std::to_string(m.member);
	Note("room: match " + Id(match.id) + " is the next online battle: fighters " + (fighters.empty() ? "-" : fighters) + ", this machine " +
	     (role == BattleRole::Fighter ? "fights" : role == BattleRole::Watcher ? "watches" : "is not in it"));
}

void RoomBattle::Drop(const char* why) {
	if (match_ && stage_ != Stage::Done) Note("room: match " + Id(match_->id) + " " + why);
	match_.reset();
	stage_ = Stage::Idle;
}

void RoomBattle::OnRoom(const Match* running, const std::vector<int>& members) {
	roomMembers_ = members;
	if (!match_) return;
	if (!running || running->id != match_->id) return Drop("is over in the room");
	match_->spectators = running->spectators;
}

void RoomBattle::OnLobby(bool open) {
	lobbyOpen_ = open;
	if (!match_ || Role() != BattleRole::Fighter || !open || stage_ != Stage::Waiting || !AllInLobby()) return;
	stage_ = Stage::Readied;
	Note("room: match " + Id(match_->id) + ": every member is in the game's lobby, Ready");
}
void RoomBattle::OnMemberLobby(int seat, bool here) {
	if (seat >= 0 && seat < kMaxMembers) here_[seat] = here;
}

void RoomBattle::OnMemberGone(int seat) { OnMemberLobby(seat, false); }

void RoomBattle::OnBattlePlan(int battle, const std::vector<PlannedMachine>& machines, int side0Slots) {
	if (battle <= lastBattle_) return;
	lastBattle_ = battle;
	if (!match_ || (stage_ != Stage::Waiting && stage_ != Stage::Readied)) return;
	stage_ = Stage::Battle;
	battle_ = battle;
	std::vector<int> planned, wanted;
	std::uint32_t slots = 0;
	for (const PlannedMachine& m : machines) slots |= m.mask;
	if (side0Slots <= 0) side0Slots = Side0Slots(slots, nullptr);
	// 2v2: every machine's game side (its slots' side), so a team the game split shows.
	bool teamsKept = true;
	std::array<int, 2> roomSideOfGameSide{-1, -1};
	for (const PlannedMachine& m : machines) {
		if (!m.mask) continue;
		planned.push_back(m.seat);
		for (int slot = 0; slot < kSlots; ++slot) {
			if (!(m.mask & (1u << slot))) continue;
			const int gameSide = SideOfSlot(slot, side0Slots);
			sideSeat_[gameSide] = m.seat;
			const int roomSide = match_->SideOf(m.seat);
			if (roomSide < 0) continue;
			if (roomSideOfGameSide[gameSide] < 0) roomSideOfGameSide[gameSide] = roomSide;
			else if (roomSideOfGameSide[gameSide] != roomSide) teamsKept = false;
		}
	}
	if (roomSideOfGameSide[0] >= 0 && roomSideOfGameSide[0] == roomSideOfGameSide[1]) teamsKept = false;
	for (const Machine& m : match_->machines) wanted.push_back(m.member);
	std::sort(planned.begin(), planned.end());
	std::sort(wanted.begin(), wanted.end());
	Note("room: match " + Id(match_->id) + " is online battle " + std::to_string(battle) + " (side 0 the first " +
	     (side0Slots > 0 ? std::to_string(side0Slots) : std::string("? (unknown)")) + " of its slots)");
	if (Role() != BattleRole::Fighter) return;
	if (planned != wanted) Report(Outcome::Failed, kWhyOtherFighters);
	else if (side0Slots <= 0) Report(Outcome::Failed, kWhySidesUnknown);
	else if (!teamsKept) Report(Outcome::Failed, kWhyOtherTeams);
}

void RoomBattle::OnBattleOver(int battle, int winnerSide) {
	if (!match_ || stage_ != Stage::Battle || battle != battle_) return;
	stage_ = Stage::Done;
	if (Role() != BattleRole::Fighter) return;
	if (winnerSide != 0 && winnerSide != 1) return Report(Outcome::Draw);
	const int seat = sideSeat_[winnerSide];
	const int side = seat == kNoMember ? -1 : match_->SideOf(seat);
	if (side < 0) return Report(Outcome::Abandoned); // the plan had no owner of that side, or one not in the match
	Report(side == 0 ? Outcome::Side1 : Outcome::Side2);
}

void RoomBattle::OnBattleCancelled(int battle, const std::string& why) {
	if (!match_ || stage_ == Stage::Done || stage_ == Stage::Idle) return;
	if (stage_ == Stage::Battle && battle != battle_) return;
	if (stage_ != Stage::Battle && battle <= lastBattle_) return; // an older battle's
	lastBattle_ = (std::max)(lastBattle_, battle);
	stage_ = Stage::Done;
	if (Role() == BattleRole::Fighter) Report(Outcome::Failed, why.empty() ? "the rollback session did not open" : why);
}

void RoomBattle::Tick(std::uint32_t nowMs) {
	if (!match_ || (stage_ != Stage::Waiting && stage_ != Stage::Readied) || Role() != BattleRole::Fighter) return;
	if (nowMs - takenAt_ < kBattleWaitMs) return;
	stage_ = Stage::Done;
	// Log only (the report's why is unchanged): the members that never said `lobby here`, e.g. a mixed build (I8).
	std::string missing;
	for (int member : Members()) {
		const bool in = member == self_ ? lobbyOpen_ : member >= 0 && member < kMaxMembers && here_[member];
		if (!in) missing += (missing.empty() ? "" : ",") + std::to_string(member);
	}
	Note("room: match " + Id(match_->id) + ": no battle; not in the game's lobby: " + (missing.empty() ? "none (all were)" : "seat " + missing));
	Report(Outcome::Failed, kWhyNoBattle);
}

void RoomBattle::Report(Outcome outcome, std::string why) {
	if (!match_ || reported_) return;
	reported_ = true;
	stage_ = Stage::Done;
	Note("room: match " + Id(match_->id) + " " + OutcomeText(outcome) + (why.empty() ? std::string() : ": " + why) + ", to the room");
	report_ = BattleReport{match_->id, outcome, std::move(why)};
}

std::optional<BattleReport> RoomBattle::TakeReport() { return std::exchange(report_, std::nullopt); }

std::vector<std::string> RoomBattle::TakeNotes() { return std::exchange(notes_, {}); }

} // namespace sfxt::room
