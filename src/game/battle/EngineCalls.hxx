#pragma once

// The engine functions the state graft calls (docs/design/EMBER_ROLLBACK_CORE.md sections 2.4 and 5.2): the getters that
// hand out the owners of the gap regions, once per battle, the replay recorder's singleton, and the scene machine's own
// exit and enter, for a restore across a KO. Everything else BattleExtras and FlowState do is plain memory over the views
// of BattleObjects.hxx; this is the one boundary that runs game code, so the tests put a fake behind it. Game thread only.
//
// Re-implemented from FRaccie's src/sfxt/Sidecar.cxx (TimeStateOf, the ActionComponent and voice getters in ForEachExtra,
// ReturnToFight; MIT, see LICENSE).

#include <cstdint>

#include "game/BattleAddresses.hxx"

namespace sfxt::game {

class EngineCalls {
public:
	virtual ~EngineCalls() = default;
	// A fighter's (Chara::Detail::Actor) ActionComponent. The getter hands out a reference that is kept for the battle
	// and never released (FRaccie's Beta 14 rule: releasing it crashed in CommandSequencer::Detail's destructor).
	virtual std::uint8_t* ActionComponent(void* fighter) = 0;
	// A fighter's voice component; null where the build has no getter (Steam). Its reference is kept too.
	virtual std::uint8_t* VoiceComponent(void* fighter) = 0;
	// The battle's time state: (Time::Director +0x4C)->slot 13, a shared_ptr whose one reference is kept.
	virtual std::uint8_t* TimeState(void* timeDirector) = 0;
	// The Battle::ReplayIO singleton (checked by its vftable); null without one.
	virtual const std::uint8_t* ReplayRecorder() = 0;
	// The scene machine's exit of its current scene (esi = machine), and its entry into the requested one (thiscall).
	virtual void ExitScene(std::uint8_t* machine) = 0;
	virtual void EnterScene(std::uint8_t* machine) = 0;
};

// The game's own functions, at the table's addresses in the loaded exe.
class GameEngineCalls final : public EngineCalls {
public:
	explicit GameEngineCalls(const BattleAddresses& addresses, const void* image = MainImage());
	std::uint8_t* ActionComponent(void* fighter) override;
	std::uint8_t* VoiceComponent(void* fighter) override;
	std::uint8_t* TimeState(void* timeDirector) override;
	const std::uint8_t* ReplayRecorder() override;
	void ExitScene(std::uint8_t* machine) override;
	void EnterScene(std::uint8_t* machine) override;

private:
	const BattleAddresses* addresses_;
	const void* image_;
};

} // namespace sfxt::game
