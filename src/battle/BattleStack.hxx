#pragma once

// Everything a battle under the rollback core needs, made once per process in the order of
// docs/design/EMBER_ROLLBACK_INGAME.md section 0: one HookSet with the battle driver's two hooks, PadIo, BattleSound,
// HudResync, BattleEffects and BattlePatches, verified and committed in ONE transaction after the port base's; then the
// engine calls and GameBattle over them. The stack lives for the process; whoever drives battles (NetplayBattle, the
// lab) registers itself with game::SetBattleDriver. Game thread.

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
#include "game/battle/HudResync.hxx"
#include "game/battle/PadIo.hxx"
#include "netplay/NetplayLog.hxx"

namespace sfxt::battle {

class BattleStack {
public:
	// The stack for the running exe, hooked; null when the exe is not one we know or the hooks did not go in (the reason
	// in *why: nothing of it is hooked then).
	static std::unique_ptr<BattleStack> Install(netplay::LogSink log, std::string* why);

	GameBattle& Game() { return *game_; }

private:
	explicit BattleStack(const game::BattleAddresses& addresses) : addresses_(addresses) {}
	bool Hook(netplay::LogSink log, std::string* why);

	const game::BattleAddresses& addresses_;
	game::HookSet hooks_;
	game::PadIo pads_;
	game::BattleSound sound_;
	game::HudResync hud_;
	game::BattleEffects effects_;
	game::BattlePatches patches_;
	std::optional<game::GameEngineCalls> engine_;
	std::optional<GameBattle> game_;
};

} // namespace sfxt::battle
