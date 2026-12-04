// The frame meter's classification of SFxT's fighters (src/ember/SfxtMeterSample): each state as the library's status
// (free, guard pose against blockstun, attack, hit, throw), hitstop as no free frame, and an attack's phases told by its
// contact, held back until the move connects or ends, both fighters' frames handed on together and in order.
#include <doctest/doctest.h>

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

// Feeds one update and keeps what came out.
struct Run {
	MeterFeed feed;
	std::vector<MeterPair> out;
	std::size_t Step(FighterFrame p1, FighterFrame p2) {
		const std::vector<MeterPair> now = feed.Feed({p1, p2});
		out.insert(out.end(), now.begin(), now.end());
		return now.size();
	}
};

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

TEST_CASE("a move that connects: startup until the hit, the hit active, the rest recovery")
{
	Run run;
	CHECK(run.Step(In(FighterState::Stand), In(FighterState::Stand)) == 1);
	// Five frames of startup: held, the move is undecided.
	for (int i = 0; i < 5; ++i) CHECK(run.Step(In(FighterState::Skill), In(FighterState::Stand)) == 0);
	CHECK(run.feed.Held() == 5);
	// The hit: both frozen, the other fighter reacting. The five held frames come out as startup, then the hit.
	CHECK(run.Step(In(FighterState::Skill, true), In(FighterState::Hit, true)) == 6);
	for (int i = 0; i < 3; ++i) CHECK(run.Step(In(FighterState::Skill, true), In(FighterState::Hit, true)) == 1);
	for (int i = 0; i < 4; ++i) CHECK(run.Step(In(FighterState::Skill), In(FighterState::Hit)) == 1);
	CHECK(run.Step(In(FighterState::Stand), In(FighterState::Hit)) == 1);
	REQUIRE(run.out.size() == 15);
	for (int i = 1; i <= 5; ++i) CHECK(run.out[static_cast<std::size_t>(i)][0].hits == Phase::Before);
	CHECK(run.out[6][0].hits == Phase::Out);
	for (int i = 7; i <= 13; ++i) CHECK(run.out[static_cast<std::size_t>(i)][0].hits == Phase::Done);
	CHECK(training::ClassifyMeter(run.out[3][0]) == training::MeterKind::Startup);
	CHECK(training::ClassifyMeter(run.out[6][0]) == training::MeterKind::Active);
	CHECK(training::ClassifyMeter(run.out[12][0]) == training::MeterKind::Recovery);
	// One move throughout: the command move the library tells moves apart by.
	CHECK(run.out[1][0].commandMove != 0);
	CHECK(run.out[1][0].commandMove == run.out[12][0].commandMove);
	// The other fighter's frames came out with them, in order.
	CHECK(run.out[6][1].status == training::ActorStatus::Damage);
}

TEST_CASE("a combo's next hit is active again; a blocked move too")
{
	Run run;
	run.Step(In(FighterState::Skill), In(FighterState::Stand));
	run.Step(In(FighterState::Skill, true), In(FighterState::Guard, true)); // blocked
	run.Step(In(FighterState::Skill), In(FighterState::Guard));
	run.Step(In(FighterState::Skill, true), In(FighterState::Guard, true)); // the second hit, a new hitstop
	run.Step(In(FighterState::Stand), In(FighterState::Guard));
	REQUIRE(run.out.size() == 5);
	CHECK(run.out[0][0].hits == Phase::Before);
	CHECK(run.out[1][0].hits == Phase::Out);
	CHECK(run.out[2][0].hits == Phase::Done);
	CHECK(run.out[3][0].hits == Phase::Out);
}

TEST_CASE("a move that ends without contact is an attack whose phases are unknown; a long one is let go")
{
	Run run;
	for (int i = 0; i < 6; ++i) CHECK(run.Step(In(FighterState::Skill), In(FighterState::Stand)) == 0);
	CHECK(run.Step(In(FighterState::Stand), In(FighterState::Stand)) == 7);
	for (int i = 0; i < 6; ++i) {
		CHECK(run.out[static_cast<std::size_t>(i)][0].hits == Phase::Untimed);
		CHECK(training::ClassifyMeter(run.out[static_cast<std::size_t>(i)][0]) == training::MeterKind::Attack);
	}
	Run held;
	std::size_t out = 0;
	for (std::size_t i = 0; i < MeterFeed::kMostHeld + 10; ++i) out += held.Step(In(FighterState::Skill), In(FighterState::Stand));
	CHECK(held.feed.Held() <= MeterFeed::kMostHeld);
	CHECK(out == 10);
}
