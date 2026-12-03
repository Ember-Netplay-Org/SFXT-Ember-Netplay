#pragma once

// The developer's proof of the match flow without the rollback core (SFXT_LOCAL_MATCH=1, docs/guides/DEV_SWITCHES.md,
// docs/design/EMBER_MATCH_FLOW.md): a room's match that both seats readied starts a LOCAL offline Versus on each copy
// from the room's data (RoomLaunch), with no game menu, and back at the main menu the room hears the result as SFV's
// RoomBattle tells it. Not netplay: each copy plays its own battle (its pads, or SFXT_BOT's bots on both sides), so
// the two copies' results may differ. What it proves is launch data -> battle -> exit -> room on every copy.
//
// The runtime hears the battle as it would a netplay one: loaded (NotifyRuntimeBattleLoaded) once the battle runs;
// once every member's battle has loaded (OnSessionSynced), Live and the GGPO phase Running, which stands in for the
// rollback session the runtime's start window waits for; the result (NotifyRuntimeMatchResult) when the battle
// finishes; the match's end (NotifyMatchEnded) back at the main menu. A battle that leaves before the room synced
// closes without a session (NotifyRuntimeBattleClosedWithoutSession). NetplayBattle takes this class's place.
// Game thread.

#include "game/MenuFlow.hxx"
#include "game/VersusLaunch.hxx"

#include "common/MatchResult.hxx"
#include "sf4e/sf4e__GameAdapter.hxx"

#include <optional>

namespace sfxte {

class LocalMatch {
public:
	// SFXT_LOCAL_MATCH=1.
	static bool Enabled();

	// Arms the launch and asks the main menu for Versus (the caller saw the main menu in front). A refusal is the
	// runtime's notice; nothing stays armed then.
	std::optional<ember::game::EntryRefusal> Enter(const sfxt::game::BattleLaunch& launch);
	// Every member's battle has loaded.
	void OnSessionSynced();
	// The runtime dropped the match before its battle started.
	void Drop();
	// The runtime ends the match (Retire, Abort, Fail): the battle leaves for the main menu.
	void Leave(sfxt::game::LeaveReason reason);
	// Every outer tick: follows MenuFlow's screens and tells the runtime.
	void Poll();

	bool Live() const { return live_; }
	sf4e::room::MatchResult Result() const { return result_; }

private:
	enum class Phase { Idle, Entering, Loaded, Running, Returning };
	void Close(const char* why);

	Phase phase_ = Phase::Idle;
	bool synced_ = false;
	bool live_ = false;
	sf4e::room::MatchResult result_ = sf4e::room::MatchResult::Abort;
};

} // namespace sfxte
