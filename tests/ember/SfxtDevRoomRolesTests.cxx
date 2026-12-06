// The dev room's roles (src/ember/DevRoomRoles.hxx) and its step clock (src/ember/DevStepTimer.hxx): each word of
// SFXT_DEV_ROOM names the door, seat, service steps and ownership the dev room's steps read.
#include <doctest/doctest.h>

#include "ember/DevRoomRoles.hxx"
#include "ember/DevStepTimer.hxx"

using namespace sfxte::devroom;

TEST_CASE("each word of SFXT_DEV_ROOM names one role")
{
	for (const Role& role : kRoles) {
		const Role* found = FindRole(role.word);
		REQUIRE(found);
		CHECK(found == &role);
	}
	CHECK_FALSE(FindRole(""));
	CHECK_FALSE(FindRole("public-watcher")); // a watcher is a private room's only
	CHECK_FALSE(FindRole("Host"));
	CHECK_FALSE(FindRole("public-"));
}

TEST_CASE("the host opens the room and owns it; the others come in by the invitation or the service")
{
	const Role& host = *FindRole("host");
	CHECK(host.WritesInvitation());
	CHECK_FALSE(host.ThroughService());
	CHECK(host.owner);
	CHECK(host.FixedSeat() == 0);
	CHECK(host.service == ServiceGoal::Trust);

	const Role& guest = *FindRole("guest");
	CHECK(guest.door == Door::Invitation);
	CHECK_FALSE(guest.WritesInvitation());
	CHECK_FALSE(guest.owner);
	CHECK(guest.FixedSeat() == 1);

	const Role& watcher = *FindRole("watcher");
	CHECK(watcher.door == Door::Invitation);
	CHECK(watcher.seat == SeatRule::Rotation);
	CHECK_FALSE(watcher.FixedSeat());
	CHECK_FALSE(watcher.owner);

	const Role& publicHost = *FindRole("public-host");
	CHECK(publicHost.ThroughService());
	CHECK_FALSE(publicHost.WritesInvitation());
	CHECK(publicHost.service == ServiceGoal::Create);
	CHECK(publicHost.owner);
	CHECK(publicHost.FixedSeat() == 0);

	const Role& publicGuest = *FindRole("public-guest");
	CHECK(publicGuest.ThroughService());
	CHECK(publicGuest.service == ServiceGoal::Find);
	CHECK_FALSE(publicGuest.owner);
	CHECK(publicGuest.FixedSeat() == 1);
}

TEST_CASE("a step's command goes at once, then not again until its interval has passed")
{
	sfxte::DevStepTimer timer;
	CHECK(timer.Every(60));
	CHECK_FALSE(timer.Every(60));
	CHECK_FALSE(timer.Late(60));
	timer.Restart();
	CHECK(timer.Every(60)); // the next step asks at once
	CHECK(timer.Every(0));  // no interval: every ask
}
