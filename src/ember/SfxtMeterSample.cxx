// What the frame meter is fed of SFxT's fighters (SfxtMeterSample.hxx).
#include "ember/SfxtMeterSample.hxx"

namespace sfxte {

namespace {

namespace training = sf4e::training;
using sfxt::game::FighterState;
using Status = training::ActorStatus;
using Phase = sf4e::bac::HitPhase;

// The library's status of each state, and its posture: 0 standing, 1 crouching, 2 in the air, -1 none of them.
struct Seen {
	unsigned status;
	int posture;
};

Seen SeenOf(FighterState state) {
	switch (state) {
	case FighterState::Stand: return {Status::Stand, 0};
	case FighterState::Crouch: return {Status::Crouch, 1};
	case FighterState::StandToCrouch: return {Status::StandToCrouch, 1};
	case FighterState::CrouchToStand: return {Status::CrouchToStand, 0};
	case FighterState::Takeoff: return {Status::StandToJump, 2};
	case FighterState::Jump: return {Status::Jump, 2};
	case FighterState::Landing: return {Status::JumpToStand, 0};
	case FighterState::TurnStand: return {Status::TurnStand, 0};
	case FighterState::TurnCrouch: return {Status::TurnCrouch, 1};
	case FighterState::TurnWalk: return {Status::TurnWalk, 0};
	case FighterState::Forward: return {Status::Forward, 0};
	case FighterState::Backward: return {Status::Backward, 0};
	case FighterState::Dash: return {Status::FrontDash, 0};
	case FighterState::Backdash: return {Status::BackDash, 0};
	// The guard pose an attack coming near puts the fighter in (proximity guard); blockstun is its own state.
	case FighterState::GuardStand: return {Status::GuardStand, 0};
	case FighterState::GuardCrouch: return {Status::GuardCrouch, 1};
	case FighterState::Guard: return {Status::DamageGuard, -1};
	// Normals, specials, supers, a tag-in attack and Cross Assault alike.
	case FighterState::Skill:
	case FighterState::Assault:
	case FighterState::RingIn: return {Status::Skill, -1};
	case FighterState::Hit: return {Status::Damage, -1};
	case FighterState::Blow: return {Status::DamageBlow, -1};
	case FighterState::Bound: return {Status::Bound, -1};
	case FighterState::Down: return {Status::Down, -1};
	case FighterState::RiseNeutral:
	case FighterState::RiseForward:
	case FighterState::RiseBack: return {Status::Rise, -1};
	case FighterState::Sequence: return {Status::Sequence, -1};
	// Leaving the screen for the partner: nothing the meter measures.
	case FighterState::RingOut: return {~0u, -1};
	}
	return {~0u, -1};
}

bool Attacking(const sfxt::game::FighterFrame& frame) {
	return frame.valid && SeenOf(frame.state).status == Status::Skill;
}

// Hit, blown away, blocking or held: what an attack that connected leaves the other fighter in.
bool Reacting(const sfxt::game::FighterFrame& frame) {
	return frame.valid && (frame.state == FighterState::Hit || frame.state == FighterState::Blow || frame.state == FighterState::Guard ||
		frame.state == FighterState::Sequence);
}

} // namespace

training::FighterSample MeterSample(const sfxt::game::FighterFrame& frame) {
	training::FighterSample sample;
	if (!frame.valid) return sample;
	const Seen seen = SeenOf(frame.state);
	sample.valid = true;
	sample.status = seen.status;
	sample.posture = seen.posture;
	sample.proximity = frame.state == FighterState::GuardStand || frame.state == FighterState::GuardCrouch;
	// Hitstop and the game's freezes stop the fighter's clock: no frame of it is counted as free.
	sample.hitStop = frame.frozen;
	sample.timeScale = frame.frozen ? 0.f : 1.f;
	// SFxT gives no count of frames until a fighter can act: free is a grounded free state, as the library reads it.
	sample.untilActionable = training::UntimedFrames;
	sample.basicActionInhibited = !training::GroundedRecoveryState(seen.status);
	return sample;
}

std::vector<MeterPair> MeterFeed::Feed(const std::array<sfxt::game::FighterFrame, 2>& fighters) {
	HeldFrame now;
	for (int side = 0; side < 2; ++side) {
		const sfxt::game::FighterFrame& own = fighters[side];
		const sfxt::game::FighterFrame& other = fighters[1 - side];
		Move& move = moves_[side];
		Move& theirs = moves_[1 - side];
		training::FighterSample& sample = now.samples[side] = MeterSample(own);
		if (!Attacking(own)) {
			if (move.serial && !move.contacted) Decide(side, Phase::Untimed); // a move that ended without contact
			move.serial = 0;
			continue;
		}
		if (!move.serial) move = {++serials_, false, move.reacting, move.frozen};
		sample.commandMove = move.serial;
		// Contact: the other fighter starts reacting, or a new hitstop starts on them while they react (a combo's next hit).
		const bool contact = Reacting(other) && (!theirs.reacting || (other.frozen && !theirs.frozen));
		if (contact && !move.contacted) Decide(side, Phase::Before);
		sample.hits = contact ? Phase::Out : move.contacted ? Phase::Done : Phase::Untimed;
		now.undecided[side] = !contact && !move.contacted;
		move.contacted = move.contacted || contact;
	}
	for (int side = 0; side < 2; ++side) {
		moves_[side].reacting = Reacting(fighters[side]);
		moves_[side].frozen = fighters[side].valid && fighters[side].frozen;
	}
	held_.push_back(now);
	// Held too long: the oldest undecided frames are drawn as an attack whose phases are unknown.
	if (held_.size() > kMostHeld)
		for (int side = 0; side < 2; ++side)
			if (held_.front().undecided[side]) held_.front().undecided[side] = false;
	return Release();
}

void MeterFeed::Decide(int side, Phase phase) {
	for (HeldFrame& held : held_) {
		if (!held.undecided[side]) continue;
		held.samples[side].hits = phase;
		held.undecided[side] = false;
	}
}

std::vector<MeterPair> MeterFeed::Release() {
	std::vector<MeterPair> out;
	while (!held_.empty() && !held_.front().undecided[0] && !held_.front().undecided[1]) {
		out.push_back(held_.front().samples);
		held_.pop_front();
	}
	return out;
}

} // namespace sfxte
