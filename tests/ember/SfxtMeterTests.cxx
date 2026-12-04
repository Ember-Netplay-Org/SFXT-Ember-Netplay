// The frame meter's classification of SFxT's fighters (src/ember/SfxtMeterSample): each state as the library's status
// (free, guard pose against blockstun, attack, hit, throw), hitstop as no free frame, and an attack's phases from its
// script's attack boxes, whether it touches anything or not; a script with none is its move's startup until a projectile
// comes out or the move attacked, its recovery after.
#include <doctest/doctest.h>

#include "ember/SfxtHitboxes.hxx"
#include "ember/SfxtMeterSample.hxx"

#include <vector>

using namespace sfxte;
using sfxt::game::FighterFrame;
using sfxt::game::FighterState;
using Phase = sf4e::bac::HitPhase;
namespace training = sf4e::training;

namespace {

FighterFrame In(FighterState state, bool frozen = false) {
	FighterFrame frame;
	frame.valid = true;
	frame.state = state;
	frame.frozen = frozen;
	return frame;
}

// A fighter in `state` playing script `action` at `frame`, whose attack boxes are `windows`.
FighterFrame Playing(FighterState state, int action, float frame, std::vector<sfxt::game::ActionWindow> windows) {
	FighterFrame f = In(state);
	f.move.valid = true;
	f.move.action = action;
	f.move.frame = frame;
	f.move.script.total = 30;
	f.move.script.interrupt = 25;
	f.move.script.attacks = std::move(windows);
	return f;
}

// A projectile actor of the pool (the address of a local stands in for one).
const int kPooled = 0;

// Both fighters; `projectileFrame` >= 0: the pooled projectile of the fighter with chara index `owner` (side * 2 +
// member) plays its script at that frame.
sfxt::game::FighterFrames Both(FighterFrame p1, FighterFrame p2, float projectileFrame = -1, std::uint32_t owner = 0) {
	sfxt::game::FighterFrames frames;
	frames.sides = {p1, p2};
	if (projectileFrame >= 0) frames.projectiles.push_back({&kPooled, 0, projectileFrame, owner});
	return frames;
}

} // namespace

TEST_CASE("each state is the library's status; the guard pose is proximity, blockstun is not")
{
	CHECK(MeterSample(In(FighterState::Stand)).status == training::ActorStatus::Stand);
	CHECK(!MeterSample(In(FighterState::Stand)).basicActionInhibited);
	CHECK(MeterSample(In(FighterState::Skill)).status == training::ActorStatus::Skill);
	CHECK(MeterSample(In(FighterState::Skill)).basicActionInhibited);
	CHECK(MeterSample(In(FighterState::Assault)).status == training::ActorStatus::Skill);
	CHECK(MeterSample(In(FighterState::Hit)).status == training::ActorStatus::Damage);
	CHECK(MeterSample(In(FighterState::Blow)).status == training::ActorStatus::DamageBlow);
	CHECK(MeterSample(In(FighterState::Sequence)).status == training::ActorStatus::Sequence);
	CHECK(MeterSample(In(FighterState::GuardCrouch)).proximity);
	CHECK(MeterSample(In(FighterState::GuardCrouch)).posture == 1);
	CHECK(!MeterSample(In(FighterState::Guard)).proximity);
	CHECK(MeterSample(In(FighterState::Guard)).status == training::ActorStatus::DamageGuard);
	CHECK(training::ClassifyMeter(MeterSample(In(FighterState::Guard))) == training::MeterKind::Guard);
	CHECK(training::ClassifyMeter(MeterSample(In(FighterState::GuardStand))) == training::MeterKind::Proximity);
	// Hitstop: the clock stands still, no free frame.
	const training::FighterSample frozen = MeterSample(In(FighterState::Stand, true));
	CHECK(frozen.hitStop);
	CHECK(frozen.timeScale == 0.f);
	CHECK(!MeterSample(FighterFrame{}).valid);
	CHECK(MeterSample(In(FighterState::RingOut)).valid);
	CHECK(training::ClassifyMeter(MeterSample(In(FighterState::RingOut))) == training::MeterKind::Unknown);
}

TEST_CASE("the window phase: out inside a box, before the first, between two, done after the last")
{
	const std::vector<sfxt::game::ActionWindow> two{{4, 6}, {9, 10}};
	CHECK(WindowPhase(two, 0, false) == Phase::Before);
	CHECK(WindowPhase(two, 3.9f, false) == Phase::Before);
	CHECK(WindowPhase(two, 4, false) == Phase::Out);
	CHECK(WindowPhase(two, 5.5f, false) == Phase::Out);
	CHECK(WindowPhase(two, 6, false) == Phase::Between);
	CHECK(WindowPhase(two, 9, false) == Phase::Out);
	CHECK(WindowPhase(two, 10, false) == Phase::Done);
	CHECK(WindowPhase(two, 2, true) == Phase::Between);
	CHECK(WindowPhase({}, 2, false) == Phase::NoHit);
}

TEST_CASE("a whiff has its startup, active and recovery from its boxes; the script's numbers are the sample's")
{
	MeterFeed feed;
	const FighterFrame stand = Playing(FighterState::Stand, 0, 0, {});
	const MeterPair first = feed.Feed(Both(Playing(FighterState::Skill, 12, 2, {{4, 7}}), stand));
	CHECK(first[0].hits == Phase::Before);
	CHECK(training::ClassifyMeter(first[0]) == training::MeterKind::Startup);
	CHECK(first[0].action == 12);
	CHECK(first[0].firstActiveFrame == 4);
	CHECK(first[0].lastActiveFrame == 7);
	CHECK(first[0].interruptibleFrame == 25);
	CHECK(first[0].totalFrames == 30);
	CHECK(first[1].action == 0);
	CHECK(first[1].hits == Phase::Untimed);
	const MeterPair active = feed.Feed(Both(Playing(FighterState::Skill, 12, 5, {{4, 7}}), stand));
	CHECK(training::ClassifyMeter(active[0]) == training::MeterKind::Active);
	const MeterPair after = feed.Feed(Both(Playing(FighterState::Skill, 12, 8, {{4, 7}}), stand));
	CHECK(training::ClassifyMeter(after[0]) == training::MeterKind::Recovery);
	CHECK(first[0].commandMove != 0);
	CHECK(first[0].commandMove == after[0].commandMove);
}

TEST_CASE("a follow-up script with no box keeps the move; a cancel into a new attack starts another")
{
	MeterFeed feed;
	const FighterFrame stand = Playing(FighterState::Stand, 0, 0, {});
	const MeterPair hit = feed.Feed(Both(Playing(FighterState::Skill, 40, 3, {{3, 8}}), stand));
	const MeterPair landing = feed.Feed(Both(Playing(FighterState::Skill, 41, 1, {}), stand));
	CHECK(landing[0].commandMove == hit[0].commandMove);
	CHECK(landing[0].hits == Phase::Done);
	const MeterPair cancel = feed.Feed(Both(Playing(FighterState::Skill, 50, 0, {{2, 4}}), stand));
	CHECK(cancel[0].commandMove != hit[0].commandMove);
	CHECK(cancel[0].hits == Phase::Before);
	// Back to neutral: the next attack is a move of its own.
	feed.Feed(Both(stand, stand));
	const MeterPair again = feed.Feed(Both(Playing(FighterState::Skill, 50, 0, {{2, 4}}), stand));
	CHECK(again[0].commandMove != cancel[0].commandMove);
}

TEST_CASE("a fireball's script: startup until the projectile comes out, that frame active, recovery after; a pooled projectile thrown again is seen again")
{
	MeterFeed feed;
	const FighterFrame stand = Playing(FighterState::Stand, 0, 0, {});
	for (int throwNumber = 0; throwNumber < 3; ++throwNumber) {
		// The pool keeps the last projectile's script running at a late frame until the next one starts it again.
		const float lingering = throwNumber == 0 ? -1.f : 40.f;
		CHECK(feed.Feed(Both(Playing(FighterState::Skill, 70, 5, {}), stand, lingering))[0].hits == Phase::Before);
		CHECK(feed.Feed(Both(Playing(FighterState::Skill, 70, 6, {}), stand, 0))[0].hits == Phase::Out);
		CHECK(feed.ProjectilesCameOut() == ProjectilesOut{true, false});
		CHECK(feed.Feed(Both(Playing(FighterState::Skill, 70, 7, {}), stand, 1))[0].hits == Phase::Done);
		CHECK(feed.ProjectilesCameOut() == ProjectilesOut{false, false});
		feed.Feed(Both(stand, stand, 30));
	}
	// A script that could not be read: no phase, the library's Attack cell.
	FighterFrame unread = In(FighterState::Skill);
	CHECK(feed.Feed(Both(unread, stand))[0].hits == Phase::Untimed);
	CHECK(training::ClassifyMeter(feed.Feed(Both(unread, stand))[0]) == training::MeterKind::Attack);
}

TEST_CASE("the hitbox viewer's frame: each box's corners on the fight's plane, its kind and whose it is")
{
	sfxt::game::FighterFrames frames;
	CHECK(!HitboxesOf(frames).valid);
	frames.boxes.push_back({10, 20, 5, 8, 2, true, 0, 1});
	CHECK(!HitboxesOf(frames).valid); // no camera
	frames.camera.valid = true;
	frames.camera.view[0] = frames.camera.view[5] = frames.camera.view[10] = frames.camera.view[15] = 1;
	frames.camera.view[8] = 3; // the z row: the plane's depth moves the translation
	frames.boxes.push_back({0, 0, 1, 1, 2, true, sfxt::game::kNoAttackKind, 0});
	frames.boxes.push_back({0, 0, 1, 1, 2, false, 0, 0});
	const training::BoxView view = HitboxesOf(frames);
	CHECK(view.valid);
	CHECK(view.view[12] == 6.f);
	REQUIRE(view.boxes.size() == 3);
	const training::Box& hit = view.boxes[0];
	CHECK(hit.kind == training::BoxKind::Hit);
	CHECK(hit.side == 1);
	CHECK(hit.x[0] == 10.f);
	CHECK(hit.x[1] == 15.f);
	CHECK(hit.y[0] == 20.f);
	CHECK(hit.y[2] == 28.f);
	CHECK(view.boxes[1].kind == training::BoxKind::Proximity);
	CHECK(view.boxes[2].kind == training::BoxKind::Hurt);
}

TEST_CASE("a projectile is its owner's alone: the other fighter's boxless move stays in its startup")
{
	MeterFeed feed;
	// Both throw fireballs (boxless scripts); P2's partner's chara index is 3, side 2.
	const FighterFrame p1 = Playing(FighterState::Skill, 70, 5, {});
	const FighterFrame p2 = Playing(FighterState::Skill, 71, 5, {});
	feed.Feed(Both(p1, p2));
	for (const std::uint32_t owner : {2u, 3u}) {
		const MeterPair out = feed.Feed(Both(p1, p2, 0, owner));
		CHECK(feed.ProjectilesCameOut() == ProjectilesOut{false, true});
		CHECK(out[0].hits == Phase::Before);
		CHECK(out[1].hits == Phase::Out);
		feed.Feed(Both(Playing(FighterState::Stand, 0, 0, {}), Playing(FighterState::Stand, 0, 0, {}), 30, owner));
		feed.Feed(Both(p1, p2, 30, owner));
	}
	// A projectile no fighter owns (never handed out: -1) is nobody's.
	const MeterPair none = feed.Feed(Both(p1, p2, 0, ~0u));
	CHECK(feed.ProjectilesCameOut() == ProjectilesOut{false, false});
	CHECK(none[0].hits == Phase::Before);
	CHECK(none[1].hits == Phase::Before);
	// A pooled projectile back in its pool is not read (the reader takes only active ones); handed out again, it comes out
	// again, whatever frame its script had lingered at.
	feed.Feed(Both(p1, p2));
	CHECK(feed.ProjectilesCameOut() == ProjectilesOut{false, false});
	CHECK(feed.Feed(Both(p1, p2, 45, 2))[1].hits == Phase::Out);
	CHECK(feed.ProjectilesCameOut() == ProjectilesOut{false, true});
}
