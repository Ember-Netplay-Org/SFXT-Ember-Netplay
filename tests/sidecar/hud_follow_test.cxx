// The cockpit the rollback HUD resync follows (net/HudFollow.hxx, B162): a stepped battle adopts its first swapped
// cockpit and passes any other, as before; an offline battle never adopts one and drops what a stepped battle left,
// so a second offline battle never meets the first one's freed cockpit (SFXT-15).
#include "net/HudFollow.hxx"
#include "test_support.hxx"

using namespace sfxt::net;

namespace {

struct Cockpit {};

void SteppedBattleAdoptsTheFirstCockpit() {
	Cockpit a, b;
	Cockpit* followed = nullptr;
	CHECK(ClassifyHudSwap(followed, &a, true) == HudSwap::Adopt);
	CHECK(followed == &a);
	CHECK(ClassifyHudSwap(followed, &a, true) == HudSwap::Follow);
	CHECK(ClassifyHudSwap(followed, &b, true) == HudSwap::Pass); // another cockpit is the game's alone
	CHECK(followed == &a);
}

void OfflineBattlesNeverAdopt() {
	Cockpit first, second;
	Cockpit* followed = nullptr;
	CHECK(ClassifyHudSwap(followed, &first, false) == HudSwap::Pass);
	CHECK(followed == nullptr);
	CHECK(ClassifyHudSwap(followed, &second, false) == HudSwap::Pass); // the next battle's cockpit
	CHECK(followed == nullptr);
}

void OfflineBattleDropsASteppedOne() {
	Cockpit online, offline, next;
	Cockpit* followed = nullptr;
	CHECK(ClassifyHudSwap(followed, &online, true) == HudSwap::Adopt);
	CHECK(ClassifyHudSwap(followed, &offline, false) == HudSwap::Pass);
	CHECK(followed == nullptr);
	CHECK(ClassifyHudSwap(followed, &next, true) == HudSwap::Adopt); // the next stepped battle adopts its own
	CHECK(followed == &next);
}

} // namespace

int main() {
	SteppedBattleAdoptsTheFirstCockpit();
	OfflineBattlesNeverAdopt();
	OfflineBattleDropsASteppedOne();
	return 0;
}
