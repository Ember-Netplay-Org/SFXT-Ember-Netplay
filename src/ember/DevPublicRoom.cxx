// The dev room's way in through SFxT's own service (DevPublicRoom.hxx).
#include "ember/DevPublicRoom.hxx"

#include "sfxt/Sfxt.hxx"

#include "netplay/OwnService.hxx"

#include <windows.h>

#include <utility>

namespace sfxte {

namespace {

namespace commands = sf4e::commands;
using sf4e::netplay::IdentityOp;
using sf4e::netplay::IdentityRequest;
using sf4e::netplay::tournament::Command;

// The dev room's request identities, far above the shell's (which counts from 1), so neither takes the other's answer.
std::uint64_t s_ticket = std::uint64_t(1) << 48, s_request = std::uint64_t(1) << 48;

// How long a step may take; the guest waits longer for the host's room to be listed.
constexpr unsigned kStepSeconds = 60, kListedSeconds = 300;

} // namespace

DevPublicRoom::DevPublicRoom(Goal goal, const sf4e::room::Rules& rules)
	: goal_(goal), rules_(sf4e::netplay::TableSetup::Same(rules)), phaseMs_(GetTickCount64())
{
}

void DevPublicRoom::AskIdentity(IdentityOp op, const std::string& bridge)
{
	IdentityRequest request;
	request.op = op;
	request.origin = sf4e::netplay::OwnServiceOrigin;
	request.bridge = bridge;
	request.ticket = ticket_ = ++s_ticket;
	sf4e::NetplayFacade::SubmitRuntimeCommand(commands::Identity{std::move(request)});
}

// Once at once, then every `seconds`: a command sent while the runtime settles may be dropped.
bool DevPublicRoom::Every(unsigned seconds)
{
	const std::uint64_t now = GetTickCount64();
	if (sentMs_ && now - sentMs_ < seconds * 1000ull) return false;
	sentMs_ = now;
	return true;
}

DevPublicRoom::Step DevPublicRoom::Stop(const std::string& why)
{
	return {std::nullopt, false, why};
}

DevPublicRoom::Step DevPublicRoom::Tick(const sf4e::NetplayFacade::RuntimeSnapshot& now)
{
	const auto& identity = now.identity;
	const auto next = [this](Phase phase) {
		phase_ = phase;
		phaseMs_ = GetTickCount64();
		sentMs_ = 0;
	};
	const unsigned limit = phase_ == Phase::Ask && goal_ == Goal::Find ? kListedSeconds : kStepSeconds;
	if (GetTickCount64() - phaseMs_ > limit * 1000ull)
		return Stop("nothing in " + std::to_string(limit) + " s (" +
			(!now.identityRefusal.empty() ? now.identityRefusal : !identity.failure.empty() ? identity.failure : now.publicRooms.failure) + ")");
	const bool answered = ticket_ && now.identityTicket == ticket_;
	switch (phase_) {
	case Phase::EmberId:
		if (identity.state == "ready" && !identity.emberId.empty()) {
			sfxt::Log("dev public room: Ember ID %s", identity.emberId.c_str());
			next(sf4e::netplay::OwnService(identity) ? Phase::Ask : Phase::Inspect);
		} else if (Every(5)) {
			AskIdentity(identity.state == "disabled" ? IdentityOp::Enable : IdentityOp::Status, {});
		}
		break;
	case Phase::Inspect:
		if (answered && identity.inspected.origin == sf4e::netplay::OwnServiceOrigin && !identity.inspected.id.empty()) {
			bridge_ = identity.inspected.id;
			next(Phase::Approve);
		} else if (answered && !identity.ok) {
			return Stop("the service " + std::string(sf4e::netplay::OwnServiceOrigin) + " was not found: " + identity.failure);
		} else if (Every(10)) {
			AskIdentity(IdentityOp::BridgeInspect, {});
		}
		break;
	case Phase::Approve:
		if (const auto* own = sf4e::netplay::OwnService(identity)) {
			sfxt::Log("dev public room: trusted %s (%s)", own->origin.c_str(), own->id.c_str());
			next(Phase::Ask);
		} else if (answered && !identity.ok) {
			return Stop("the service was not trusted: " + identity.failure);
		} else if (Every(10)) {
			AskIdentity(IdentityOp::BridgeApprove, bridge_);
		}
		break;
	case Phase::Ask: {
		const auto* own = sf4e::netplay::OwnService(identity);
		if (!own) return Stop("the own service is no longer trusted");
		if (goal_ == Goal::Trust) return {std::nullopt, true, {}};
		bridge_ = own->id;
		Command request;
		request.bridgeId = bridge_;
		request.request = request_ = ++s_request;
		if (goal_ == Goal::Create) {
			request.op = Command::Op::RoomCreate;
			request.roomName = "SFxT dev room";
			request.capacity = 8;
		} else {
			const auto& rooms = now.publicRooms;
			if (rooms.bridge != bridge_ || rooms.rooms.empty()) {
				// The list again until a room is in it.
				if (!rooms.loading && Every(5)) {
					Command list;
					list.op = Command::Op::RoomList;
					list.bridgeId = bridge_;
					sf4e::NetplayFacade::SubmitRuntimeCommand(commands::Tournament{std::move(list)});
				}
				break;
			}
			request.op = Command::Op::RoomTicket;
			request.roomId = rooms.rooms.front().id;
			sfxt::Log("dev public room: asking for a ticket to room %s (%s)", request.roomId.c_str(), rooms.rooms.front().name.c_str());
		}
		if (goal_ == Goal::Create) sfxt::Log("dev public room: creating a room on %s", bridge_.c_str());
		sf4e::NetplayFacade::SubmitRuntimeCommand(commands::Tournament{std::move(request)});
		next(Phase::Answer);
		break;
	}
	case Phase::Answer: {
		const auto& rooms = now.publicRooms;
		if (rooms.answered != request_) break;
		if (!rooms.failure.empty()) return Stop("the service refused: " + rooms.failure);
		commands::JoinRoom join;
		join.generation = now.session.generation;
		join.invitation = rooms.admission.invitation;
		join.publicTicket = rooms.admission.ticket;
		if (goal_ == Goal::Create) join.createdRules = rules_;
		sfxt::Log("dev public room: admitted to room %s", rooms.admission.room.id.c_str());
		return {std::move(join), false, {}};
	}
	}
	return {};
}

} // namespace sfxte
