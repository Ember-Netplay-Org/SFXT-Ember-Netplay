#pragma once

// The dev room's way in through SFxT's own service (docs/guides/DEV_SWITCHES.md, SFXT_DEV_ROOM=public-host|public-guest
// and SFXT_DEV_TRUST; docs/design/PUBLIC_ROOMS.md, "Testing"): the steps a player takes on the Ember ID, Linked accounts
// and Public rooms screens, sent as runtime commands, so two copies on one machine meet in a public room with no hands
// on either. A lab build's only, ticked by DevRoom (DevRoom.cxx) until it has a room to join.
//
//   Trust   this copy's Ember ID made (or read) and the product's own service (netplay::OwnServiceOrigin, the build's
//           EMBER_SERVICE) looked up and trusted, as Linked accounts' Look up and Trust do
//   Create  the host: a public room on that service, of `rules`, then joined with its admission and those rules, as the
//           Create public room page does
//   Find    the guest: the service's list read until a room is in it, then that room's ticket asked and joined with
//
// Each step logs one "dev public room:" line. Game thread (Ember's tick).

#include "ember/DevRoomRoles.hxx"
#include "ember/DevStepTimer.hxx"

#include "netplay/TableSetup.hxx"
#include "sf4e/sf4e__NetplayFacade.hxx"

#include <cstdint>
#include <optional>
#include <string>

namespace sfxte {

class DevPublicRoom {
public:
	using Goal = devroom::ServiceGoal;

	// What a tick came to: still working, the join to submit (Create and Find), trusted (Trust), or stopped with why.
	struct Step {
		std::optional<sf4e::commands::JoinRoom> join;
		bool trusted = false;
		std::string stopped;
	};

	DevPublicRoom(Goal goal, const sf4e::room::Rules& rules);

	Step Tick(const sf4e::NetplayFacade::RuntimeSnapshot& now);

private:
	enum class Phase { EmberId, Inspect, Approve, Ask, Answer };

	// An identity request to the own service; its ticket is the one the snapshot's identityTicket names when answered.
	void AskIdentity(sf4e::netplay::IdentityOp op, const std::string& bridge);
	Step Stop(const std::string& why);

	Goal goal_;
	sf4e::netplay::TableSetup rules_;
	Phase phase_ = Phase::EmberId;
	DevStepTimer timer_; // the phase's
	std::uint64_t ticket_ = 0, request_ = 0;
	std::string bridge_;
};

} // namespace sfxte
