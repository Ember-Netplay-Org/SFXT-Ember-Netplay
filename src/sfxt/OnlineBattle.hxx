#pragma once

#include <cstdint>
#include <vector>

#include "OnlineBattleLog.hxx"

// The game's battles as the sidecar sees them (BUILD_PLAN §3 SC3, SC2): on each new battle System it finds the
// Input::Director (OnlineBuild::inputDirectorVftable, D = [director + 0x54]) and logs the director's lines and per-round
// transitions (OnlineBattleLog). A battle the room armed (ArmRoomBattle) is a room battle: it runs on the sidecar's
// N-machine GGPO netplay (Sidecar.cxx), which reads it here and reports its figures back for the I10 e2e lines.
namespace sfxt::online {

// Around the game's System::Update (Sidecar.cxx UpdateHook), on the game thread.
void BeforeUpdate(void* system);
void AfterUpdate(void* system);
// Once per rendered frame (Sidecar.cxx FrameEndHook): a battle whose System stopped updating has ended (it was
// destroyed, or the game left it on a disconnect), and its over line is logged.
void Tick();

// The room's match (PIVOT_SF4_STYLE.md START/GGPO-V): the next battle System to open is a room battle, with this
// machine's slots in it (0: it watches). Nothing arms one until the room starts matches (package START); until then
// every battle is local and the netplay below is never entered.
void ArmRoomBattle(uint32_t localMask);
// A room battle is armed or runs (the MatchStart seed hook seeds it before its GGPO session opens).
bool RoomBattleNow();

// A room battle, as the netplay needs it.
struct RoomBattle {
	int number = 0;         // the I10 room battle counter: bslots n
	void* system = nullptr;
	uint32_t localMask = 0; // this machine's slots, as armed (0 watching)
	uint32_t humans = 0;    // D+0x4C
	uint32_t slots = 0;     // D+0x28
	bool spectator = false; // armed with no slot
};
// The room battle on this System, from its first Update until its System is gone (a rematch on the same System is a
// new battle with a new number). False otherwise: no battle, or a local one.
bool RoomBattleOf(void* system, RoomBattle& out);
// The battle with this number still has its System.
bool RoomBattleAlive(int number);

// The netplay's side of a room battle's I10 lines: its start line once the plan is decided (before that the members'
// roles are not known; a battle whose plan never opens a session logs it with what is known at its end), and the
// figures its summary line takes (sent as they change: the summary is logged when the match is counted, which may be
// before the netplay ends).
void LogGgpoStart(int number, int members, const std::vector<int>& machines, const std::vector<int>& spectators, int delay);
void ReportGgpo(int number, const GgpoTotals& totals);

} // namespace sfxt::online
