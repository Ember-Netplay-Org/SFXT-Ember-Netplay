#pragma once

// The dev room's roles (DevRoom.hxx, docs/guides/DEV_SWITCHES.md, SFXT_DEV_ROOM): each word of SFXT_DEV_ROOM names one
// row of kRoles, and the dev room's steps read the row instead of asking which side, which door and which seat:
//
//   door     how the copy gets into the room after its setup: it opens a private room (and writes the invitation), it
//            joins with the invitation in the file, or the own service's steps end in a public room's join (DevPublicRoom)
//   seat     the seat it takes: P1, P2, or the one the room's rotation gives it from the busy table's queue (a watcher)
//   service  what the own service's steps do for it: a public room's Create or Find; a private room's copy only trusts
//            the service, and only with SFXT_DEV_TRUST=1
//   owner    whether it owns the room, so SFXT_DEV_LEAVE's kick and close are its to send
//
// Pure, for the tests.

#include <optional>
#include <string_view>

namespace sfxte::devroom {

enum class Door { Opens, Invitation, Service };
enum class SeatRule { P1, P2, Rotation };
// The own service's steps (DevPublicRoom): trust the service, then create a public room or find one.
enum class ServiceGoal { Trust, Create, Find };

struct Role {
	std::string_view word; // SFXT_DEV_ROOM's word
	Door door;
	SeatRule seat;
	ServiceGoal service;
	bool owner;

	// Whether the own service's steps come before the room whatever SFXT_DEV_TRUST says.
	constexpr bool ThroughService() const { return door == Door::Service; }
	// The room's opening writes the invitation for the others.
	constexpr bool WritesInvitation() const { return door == Door::Opens; }
	// The seat this role takes by itself; none for one the room's rotation gives.
	constexpr std::optional<int> FixedSeat() const
	{
		return seat == SeatRule::P1 ? std::optional<int>(0) : seat == SeatRule::P2 ? std::optional<int>(1) : std::nullopt;
	}
};

inline constexpr Role kRoles[] = {
	{"host", Door::Opens, SeatRule::P1, ServiceGoal::Trust, true},
	{"guest", Door::Invitation, SeatRule::P2, ServiceGoal::Trust, false},
	{"watcher", Door::Invitation, SeatRule::Rotation, ServiceGoal::Trust, false},
	{"public-host", Door::Service, SeatRule::P1, ServiceGoal::Create, true},
	{"public-guest", Door::Service, SeatRule::P2, ServiceGoal::Find, false},
};

// The role SFXT_DEV_ROOM's word names; null for any other word.
constexpr const Role* FindRole(std::string_view word)
{
	for (const Role& role : kRoles)
		if (role.word == word) return &role;
	return nullptr;
}

} // namespace sfxte::devroom
