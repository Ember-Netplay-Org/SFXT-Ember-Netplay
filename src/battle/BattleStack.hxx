#pragma once

// Everything a battle under the rollback core needs, made once per process in the order of
// docs/design/EMBER_ROLLBACK_INGAME.md section 0: one HookSet with the battle driver's two hooks, PadIo, BattleSound,
// HudUndo, BattleEffects, BattlePatches and IntroSkip, verified and committed in ONE transaction after the port base's;
// then the engine calls and GameBattle over them. The stack lives for the process and is the ONE composition of the core's hooks:
// whoever drives battles (NetplayBattle in the product, lab/SyncTestLab in a lab build) builds on it and registers
// itself with game::SetBattleDriver. Game thread.

#include <memory>
#include <optional>
#include <string>

#include "battle/GameBattle.hxx"
#include "game/BattleAddresses.hxx"
#include "game/HookSet.hxx"
#include "game/battle/BattleEffects.hxx"
#include "game/battle/BattlePatches.hxx"
#include "game/battle/BattleSound.hxx"
#include "game/battle/EngineCalls.hxx"
#include "game/battle/HudUndo.hxx"
#include "game/battle/IntroSkip.hxx"
#include "game/battle/PadIo.hxx"
#include "netplay/NetplayLog.hxx"

namespace sfxt::battle {

class BattleStack {
public:
	// The stack for the running exe, hooked; null when the exe is not one we know or the hooks did not go in (the reason
	// in *why: nothing of it is hooked then). `matchStarted` is told every match's start, offline ones included (the port
	// base's guests' caches: BattlePatches::SetMatchStarted).
	static std::unique_ptr<BattleStack> Install(netplay::LogSink log, game::BattlePatches::MatchStarted matchStarted,
	                                            std::string* why);

	GameBattle& Game() { return *game_; }
	const game::BattleAddresses& Addresses() const { return addresses_; }
	// The modules a lab reads beside GameBattle (its sound lines, its effects census).
	game::BattleSound& Sound() { return sound_; }
	game::BattleEffects& Effects() { return effects_; }

private:
	explicit BattleStack(const game::BattleAddresses& addresses) : addresses_(addresses) {}
	bool Hook(netplay::LogSink log, game::BattlePatches::MatchStarted matchStarted, std::string* why);

	const game::BattleAddresses& addresses_;
	game::HookSet hooks_;
	game::PadIo pads_;
	game::BattleSound sound_;
	game::HudUndo hud_;
	game::BattleEffects effects_;
	game::BattlePatches patches_;
	game::IntroSkip introSkip_;
	std::optional<game::GameEngineCalls> engine_;
	std::optional<GameBattle> game_;
};

} // namespace sfxt::battle
