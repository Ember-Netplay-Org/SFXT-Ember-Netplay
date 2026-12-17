// A developer's netplay battle between N copies with no room (DevMesh.hxx).
#include <winsock2.h> // before anything that brings in windows.h

#include "ember/DevMesh.hxx"

#include "battle/NetplayBattle.hxx"
#include "ember/RoomBattle.hxx"
#include "game/MenuFlow.hxx"
#include "game/VersusLaunch.hxx"
#include "sfxt/Sfxt.hxx"

#include "common/InputDelay.hxx"
#include "common/RematchInput.hxx"

#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string>
#include <variant>

namespace sfxte {

namespace {

struct MeshPlan {
	int me = 0, machines = 2, matches = 1;
	unsigned basePort = 0;
	int delay = 2;
	int rematches = 0;
	std::uint32_t seed = 0x5EED0000u;
	sfxt::game::Lineup lineup = sfxt::game::Lineup::Singles;
};

// SFXT_DEV_MESH as a plan, or nothing (unset, or not understood: said once).
std::optional<MeshPlan> ReadPlan() {
	const char* mesh = std::getenv("SFXT_DEV_MESH");
	if (!mesh || !*mesh) return std::nullopt;
	MeshPlan plan;
	const int read = std::sscanf(mesh, "%d,%d,%u,%d", &plan.me, &plan.machines, &plan.basePort, &plan.matches);
	if (const char* delay = std::getenv("SFXT_DEV_DELAY")) plan.delay = std::atoi(delay);
	if (const char* count = std::getenv("SFXT_MESH_REMATCHES")) plan.rematches = std::atoi(count);
	if (const char* seed = std::getenv("SFXT_LAB_SEED")) plan.seed = static_cast<std::uint32_t>(std::strtoul(seed, nullptr, 16));
	if (const char* pairs = std::getenv("SFXT_FORCE_PAIRS"))
		plan.lineup = sfxt::game::PairLineupOfWord(pairs).value_or(sfxt::game::Lineup::Singles);
	const bool usable = read >= 3 && plan.machines == sfxt::game::SeatsOf(plan.lineup) &&
		plan.me >= 0 && plan.me < plan.machines && plan.basePort > 0 && plan.basePort + plan.machines <= 65535 && plan.matches >= 1 &&
		plan.delay >= 0 && plan.delay <= sf4e::InputDelayWireCeiling && plan.rematches >= 0 && plan.rematches <= 20;
	if (!usable) {
		sfxt::Log("dev mesh: SFXT_DEV_MESH=%s needs <me>,<machines for %s>,<base port>[,<matches>] and a valid delay: off", mesh, sfxt::game::Name(plan.lineup));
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

sfxt::netplay::FighterSeat SeatOf(const MeshPlan& mesh) {
	sfxt::netplay::FighterSeat seat;
	seat.player = mesh.me;
	seat.machines = mesh.machines;
	seat.inputDelay = mesh.delay;
	seat.localPort = static_cast<std::uint16_t>(mesh.basePort + static_cast<unsigned>(mesh.me));
	for (int p = 0; p < mesh.machines; ++p)
		if (p != mesh.me) seat.peers[static_cast<std::size_t>(p)] = {"127.0.0.1", static_cast<std::uint16_t>(mesh.basePort + static_cast<unsigned>(p))};
	return seat;
}

// Exercise real synchronized WIN gates and engine restarts without a room
// service. This supplies only a fighter's Rematch answer, never a scene press.
unsigned ChooseRematch() {
	const auto* battle = RoomBattles().Netplay();
	return battle && battle->ResultScreenUp() ? sf4e::rematch::ChoiceBit : 0u;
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
			if (!battle.StartSession(SeatOf(plan_), &why, plan_.lineup)) {
				sfxt::Log("dev mesh: the session did not start: %s", why.c_str());
				battle.Leave(sfxt::game::LeaveReason::Aborted);
			} else if (plan_.rematches && battle.RestartAvailable()) {
				remaining_ = plan_.rematches;
				previous_ = battle.SetPromptSource(&ChooseRematch);
			}
		}
		if (const std::optional<sfxt::battle::Ending> ending = battle.TakeEnding()) {
			if (remaining_) {
				sfxt::Log("dev mesh: ended with %d rematches missing", remaining_);
				battle.SetPromptSource(previous_);
				remaining_ = 0;
			}
			armed_ = false;
			sfxt::Log("dev mesh: match %d ended (%s%s)", ++played_, sfxt::battle::Name(ending->kind), ending->sessionStarted ? "" : ", no session");
			if (played_ == plan_.matches) sfxt::Log("dev mesh: done");
		}
		// The games' results and restarts are the room's facts; the checkpoints and the "result final" line say them here.
		while (const auto event = battle.TakeEvent()) {
			if (remaining_ && std::holds_alternative<sfxt::battle::GameRestarted>(*event) && --remaining_ == 0)
				battle.SetPromptSource(previous_);
		}
	}

private:
	MeshPlan plan_;
	sfxt::battle::NetplayBattle::PromptSource previous_ = nullptr;
	int remaining_ = 0;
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
