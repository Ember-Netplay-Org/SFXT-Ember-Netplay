#include "battle/BattleStack.hxx"

#include <utility>
#include <variant>

#include "game/BattleDriver.hxx"

namespace sfxt::battle {

namespace {

// HookSet has no wording of its own.
const char* Describe(game::HookStatus status) {
	switch (status) {
	case game::HookStatus::Ok: return "ok";
	case game::HookStatus::AlreadyCommitted: return "already committed";
	case game::HookStatus::TargetMismatch: return "a target is not what the table expects (prologue or slot)";
	case game::HookStatus::SlotWriteFailed: return "a vftable page could not be written";
	case game::HookStatus::AttachFailed: return "Detours refused a target";
	case game::HookStatus::CommitFailed: return "the transaction failed";
	}
	return "?";
}

} // namespace

std::unique_ptr<BattleStack> BattleStack::Install(netplay::LogSink log, game::BattlePatches::MatchStarted matchStarted,
                                                  std::string* why) {
	const game::DetectResult build = game::Detect(game::MainImage());
	if (const game::DetectError* error = std::get_if<game::DetectError>(&build)) {
		*why = game::Describe(*error);
		return nullptr;
	}
	const game::BattleAddresses* addresses = game::BattleAddressesFor(std::get<game::ExeBuild>(build));
	if (!addresses) {
		*why = "no address table for this exe build";
		return nullptr;
	}
	// SimFrame runs every driven update's jobs on the game thread through the scheduler's worker switch; the effect
	// hooks rely on it (BattleEffects).
	if (!addresses->jobs.scheduler.va) {
		*why = "the address table has no job scheduler";
		return nullptr;
	}
	netplay::Logf(log, "battle: %s exe", game::Name(std::get<game::ExeBuild>(build)));
	std::unique_ptr<BattleStack> stack(new BattleStack(*addresses));
	if (!stack->Hook(std::move(log), matchStarted, why)) return nullptr;
	return stack;
}

bool BattleStack::Hook(netplay::LogSink log, game::BattlePatches::MatchStarted matchStarted, std::string* why) {
	const game::BattleAddresses& a = addresses_;
	game::InstallBattleDriver(hooks_, a);
	pads_.InstallInto(hooks_, a);
	sound_.InstallInto(hooks_, a);
	hud_.InstallInto(hooks_, a);
	effects_.InstallInto(hooks_, a);
	// Netplay needs R25: the game's projectile clamp reads the camera, which a rollback leaves a few ULP off, and the hash
	// leaves the camera's aim out on the strength of it (BattlePatches.hxx, HashMasks.cxx).
	if (!patches_.InstallInto(hooks_, a)) {
		*why = "R25's site (the projectiles' camera clamp) not found in this exe";
		return false;
	}
	demoSkips_.InstallInto(hooks_, a);
	patches_.SetMatchStarted(matchStarted);
	const game::HookResult hooked = hooks_.Commit();
	if (!hooked) {
		*why = std::string("hooks not installed: ") + Describe(hooked.status) + " at " + hooked.hook + " (detours " +
		       std::to_string(hooked.detours) + ")";
		return false;
	}
	netplay::Logf(log, "battle: %zu hooks verified and committed in one transaction", hooks_.Size());
	engine_.emplace(a);
	game_.emplace(a, GameModules{*engine_, pads_, sound_, hud_, effects_, patches_, demoSkips_}, std::move(log));
	return true;
}

} // namespace sfxt::battle
