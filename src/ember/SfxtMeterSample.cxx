// What the frame meter is fed of SFxT's fighters (SfxtMeterSample.hxx).
#include "ember/SfxtMeterSample.hxx"

#include <algorithm>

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

Phase WindowPhase(const std::vector<sfxt::game::ActionWindow>& windows, float frame, bool attackedBefore) {
	if (windows.empty()) return Phase::NoHit;
	const int at = static_cast<int>(frame);
	bool ahead = false, behind = false;
	for (const sfxt::game::ActionWindow& window : windows) {
		if (window.start <= at && at < window.end) return Phase::Out;
		ahead = ahead || at < window.start;
		behind = behind || at >= window.end;
	}
	if (!ahead) return Phase::Done;
	return behind || attackedBefore ? Phase::Between : Phase::Before;
}

training::FighterSample MeterFeed::Sample(const sfxt::game::FighterFrame& frame, MeterMove& move, bool projectileOut) {
	training::FighterSample sample = MeterSample(frame);
	const sfxt::game::ActionFrame& script = frame.move;
	if (script.valid) {
		sample.action = script.action;
		sample.actionFrame = script.frame;
		if (script.script.total > 0) sample.totalFrames = script.script.total;
		if (script.script.interrupt > 0 && script.script.interrupt <= script.script.total) sample.interruptibleFrame = script.script.interrupt;
		for (const sfxt::game::ActionWindow& window : script.script.attacks) {
			sample.firstActiveFrame = sample.firstActiveFrame < 0 ? window.start : (std::min)(sample.firstActiveFrame, window.start);
			sample.lastActiveFrame = (std::max)(sample.lastActiveFrame, window.end);
		}
		if (sample.firstActiveFrame >= 0) sample.boundaryProvenance = training::BoundaryProvenance::BacActionHeader;
	}
	if (!frame.valid || sample.status != Status::Skill || !script.valid) {
		move = {};
		return sample;
	}
	const bool ownAttack = !script.script.attacks.empty();
	if (!move.serial || (script.action != move.action && ownAttack && move.attacked)) move = {++serials_, script.action, false};
	move.action = script.action;
	sample.commandMove = move.serial;
	Phase phase = WindowPhase(script.script.attacks, script.frame, move.attacked);
	if (phase == Phase::NoHit) phase = projectileOut ? Phase::Out : move.attacked ? Phase::Done : Phase::Before;
	sample.hits = phase;
	move.attacked = move.attacked || phase == Phase::Out;
	return sample;
}

MeterPair MeterFeed::Feed(const sfxt::game::FighterFrames& fighters) {
	// A projectile came out: its owner's move threw it, when that move's script has no attack box of its own.
	ProjectilesOut out{};
	for (const sfxt::game::ProjectileFrame& now : fighters.projectiles) {
		const auto before = std::find_if(projectiles_.begin(), projectiles_.end(),
			[&](const sfxt::game::ProjectileFrame& was) { return was.actor == now.actor; });
		const bool fresh = before == projectiles_.end() || now.action != before->action || now.frame < before->frame;
		if (const std::optional<std::uint8_t> side = sfxt::game::SideOfCharaIndex(now.owner); fresh && side) out[*side] = true;
	}
	projectiles_ = fighters.projectiles;
	projectilesOut_ = out;
	MeterPair samples;
	for (int side = 0; side < 2; ++side) {
		const sfxt::game::FighterFrame& own = fighters.sides[side];
		samples[side] = Sample(own, moves_[side], out[side] && own.move.valid && own.move.script.attacks.empty());
	}
	return samples;
}

} // namespace sfxte
