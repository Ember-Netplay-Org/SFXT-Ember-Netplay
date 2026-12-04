#pragma once

// SFXT_NETPLAY_BOT=<profile>[,<seed>] (lab builds; docs/guides/DEV_SWITCHES.md): this machine's side of a room's netplay
// match played by LabBot instead of the controller, as rung R3 plays (docs/design/EMBER_ROLLBACK_CORE.md section 7):
// each copy's bot plays its own side, so the two copies' inputs differ and GGPO predicts across them. Declared apart
// from LabBot.hxx and battle/NetplayBattle.hxx so the sidecar sees none of the core's headers (lab/LabInstall.hxx).

#include <optional>

#include "lab/LabOptions.hxx"

namespace sfxt::battle {
class PadSource;
}

namespace sfxt::lab {

// The process's bot for the switch's choice (DevSwitches::netplayBot), or null without one.
battle::PadSource* NetplayBotFrom(const std::optional<BotChoice>& choice);

} // namespace sfxt::lab
