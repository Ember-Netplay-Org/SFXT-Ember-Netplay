// A developer's netplay battle between N copies with no room (DevMesh.hxx).
#include <winsock2.h> // before anything that brings in windows.h

#include "ember/DevMesh.hxx"

#include "battle/NetplayBattle.hxx"
#include "ember/RoomBattle.hxx"
#include "game/MenuFlow.hxx"
#include "game/VersusLaunch.hxx"
#include "sfxt/Sfxt.hxx"

#include "common/InputDelay.hxx"

#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string>

namespace sfxte {

namespace {

struct MeshPlan {
	int me = 0, machines = 2, matches = 1;
	unsigned basePort = 0;
	int delay = 2;
	std::uint32_t seed = 0x5EED0000u;
};

// SFXT_DEV_MESH as a plan, or nothing (unset, or not understood: said once).
std::optional<MeshPlan> ReadPlan() {
	const char* mesh = std::getenv("SFXT_DEV_MESH");
	if (!mesh || !*mesh) return std::nullopt;
	MeshPlan plan;
	const int read = std::sscanf(mesh, "%d,%d,%u,%d", &plan.me, &plan.machines, &plan.basePort, &plan.matches);
	if (const char* delay = std::getenv("SFXT_DEV_DELAY")) plan.delay = std::atoi(delay);
	if (const char* seed = std::getenv("SFXT_LAB_SEED")) plan.seed = static_cast<std::uint32_t>(std::strtoul(seed, nullptr, 16));
	const bool usable = read >= 3 && (plan.machines == 2 || plan.machines == 4) &&
		plan.me >= 0 && plan.me < plan.machines && plan.basePort > 0 && plan.basePort + plan.machines <= 65535 && plan.matches >= 1 &&
		plan.delay >= 0 && plan.delay <= sf4e::InputDelayWireCeiling;
	if (!usable) {
		sfxt::Log("dev mesh: SFXT_DEV_MESH=%s is not <me>,<machines 2 or 4>,<base port>[,<matches>] (or SFXT_DEV_DELAY is out of range): off", mesh);
		return std::nullopt;
	}
	// A room's match has Winsock started by the room's match session; with no room, GGPO's socket needs it from here (once
	// for the process: the mesh's plan is read once).
	WSADATA winsock{};
	if (const int failed = WSAStartup(MAKEWORD(2, 2), &winsock)) {
		sfxt::Log("dev mesh: Winsock did not start (%d): off", failed);
		return std::nullopt;
	}
	sfxt::Log("dev mesh: GGPO player %d of %d at 127.0.0.1:%u, delay %d, %d match(es), battle seed %08x", plan.me + 1, plan.machines,
	          plan.basePort + static_cast<unsigned>(plan.me), plan.delay, plan.matches, plan.seed);
	return plan;
}

sfxt::battle::SessionPlan SessionPlanOf(const MeshPlan& mesh) {
	sfxt::battle::SessionPlan plan;
	plan.localPlayer = mesh.me;
	plan.sidePlayers = mesh.machines == 4 ? sfxt::game::SidePlayers::Two : sfxt::game::SidePlayers::One;
	plan.inputDelay = mesh.delay;
	plan.localPort = static_cast<std::uint16_t>(mesh.basePort + static_cast<unsigned>(mesh.me));
	for (int p = 0; p < mesh.machines; ++p)
		if (p != mesh.me) plan.remotes[static_cast<std::size_t>(p)] = {"127.0.0.1", static_cast<std::uint16_t>(mesh.basePort + static_cast<unsigned>(p))};
	return plan;
}

class DevMesh {
public:
	explicit DevMesh(const MeshPlan& plan) : plan_(plan) {}

	void Tick(sfxt::battle::NetplayBattle& battle) {
		using sfxt::battle::BattlePhase;
		if (played_ >= plan_.matches) return;
		if (battle.Phase() == BattlePhase::Idle && !armed_ && sfxt::game::MainMenuInFront() && sfxt::game::LaunchArmed()) {
			armed_ = battle.Arm(plan_.seed);
			started_ = false;
			if (armed_) sfxt::Log("dev mesh: armed for match %d", played_ + 1); // the harness enters Versus now
		}
		if (armed_ && !started_ && battle.Phase() == BattlePhase::Loaded) {
			started_ = true;
			std::string why;
			if (!battle.StartSession(SessionPlanOf(plan_), &why)) {
				sfxt::Log("dev mesh: the session did not start: %s", why.c_str());
				battle.Leave(sfxt::game::LeaveReason::Aborted);
			}
		}
		if (const std::optional<sfxt::battle::Ending> ending = battle.TakeEnding()) {
			armed_ = false;
			sfxt::Log("dev mesh: match %d ended (%s%s)", ++played_, sfxt::battle::Name(ending->kind), ending->sessionStarted ? "" : ", no session");
			if (played_ == plan_.matches) sfxt::Log("dev mesh: done");
		}
		(void)battle.TakeResult(); // the room's fact; the checkpoints and the "result final" line say it here
	}

private:
	MeshPlan plan_;
	bool armed_ = false, started_ = false;
	int played_ = 0;
};

} // namespace

void TickDevMesh() {
	static std::optional<DevMesh> mesh = [] {
		const std::optional<MeshPlan> plan = ReadPlan();
		return plan ? std::optional<DevMesh>(DevMesh(*plan)) : std::nullopt;
	}();
	if (!mesh) return;
	if (sfxt::battle::NetplayBattle* battle = RoomBattles().Netplay()) mesh->Tick(*battle);
}

} // namespace sfxte
