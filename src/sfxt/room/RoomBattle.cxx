#include "RoomBattle.hxx"

#include <algorithm>
#include <utility>

namespace sfxt::room {
namespace {

std::string Id(std::uint32_t match) { return std::to_string(match); }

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
	readyAt_ = 0;
	readyPending_ = reported_ = false;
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
	readyPending_ = false;
}

void RoomBattle::OnRoomMatch(const Match* running) {
	if (!match_) return;
	if (!running || running->id != match_->id) return Drop("is over in the room");
	match_->spectators = running->spectators;
}

void RoomBattle::OnLobby(const LobbyView& lobby, std::uint32_t nowMs) {
	lobbyOpen_ = lobby.open;
	if (!match_ || Role() != BattleRole::Fighter || !lobby.open) return;
	if (stage_ == Stage::Waiting && AllInLobby()) {
		stage_ = Stage::Readied;
		readyPending_ = true;
		readyAt_ = nowMs;
		Note("room: match " + Id(match_->id) + ": every member is in the game's lobby, Ready");
	} else if (stage_ == Stage::Readied && lobby.ready == 0 && nowMs - readyAt_ >= kReadyRetryMs) {
		readyPending_ = true;
		readyAt_ = nowMs;
		Note("room: match " + Id(match_->id) + ": the lobby did not take the Ready, again");
	}
}

void RoomBattle::OnMemberLobby(int seat, bool here) {
	if (seat >= 0 && seat < kMaxMembers) here_[seat] = here;
}

void RoomBattle::OnMemberGone(int seat) { OnMemberLobby(seat, false); }

void RoomBattle::OnBattlePlan(int battle, const std::vector<PlannedMachine>& machines) {
	if (battle <= lastBattle_) return;
	lastBattle_ = battle;
	if (!match_ || (stage_ != Stage::Waiting && stage_ != Stage::Readied)) return;
	stage_ = Stage::Battle;
	battle_ = battle;
	readyPending_ = false;
	std::vector<int> planned, wanted;
	for (const PlannedMachine& m : machines) {
		if (!m.mask) continue;
		planned.push_back(m.seat);
		if (m.mask & 0x3u) sideSeat_[0] = m.seat;
		if (m.mask & 0xCu) sideSeat_[1] = m.seat;
	}
	for (const Machine& m : match_->machines) wanted.push_back(m.member);
	std::sort(planned.begin(), planned.end());
	std::sort(wanted.begin(), wanted.end());
	Note("room: match " + Id(match_->id) + " is online battle " + std::to_string(battle));
	if (planned != wanted && Role() == BattleRole::Fighter) Report(Outcome::Failed, kWhyOtherFighters);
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
	Report(Outcome::Failed, kWhyNoBattle);
}

void RoomBattle::Report(Outcome outcome, std::string why) {
	if (!match_ || reported_) return;
	reported_ = true;
	stage_ = Stage::Done;
	readyPending_ = false;
	Note("room: match " + Id(match_->id) + " " + OutcomeText(outcome) + (why.empty() ? std::string() : ": " + why) + ", to the room");
	report_ = BattleReport{match_->id, outcome, std::move(why)};
}

bool RoomBattle::TakeReady() { return std::exchange(readyPending_, false); }

std::optional<BattleReport> RoomBattle::TakeReport() { return std::exchange(report_, std::nullopt); }

std::vector<std::string> RoomBattle::TakeNotes() { return std::exchange(notes_, {}); }

} // namespace sfxt::room
