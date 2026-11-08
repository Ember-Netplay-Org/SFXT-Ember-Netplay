#pragma once

#include <cstdint>
#include <vector>

#include "OnlineBattleLog.hxx"

// The game's online battles as the sidecar sees them (BUILD_PLAN §3 SC3, SC2): on each new battle System it finds the
// Input::Director (OnlineBuild::inputDirectorVftable, D = [director + 0x54]) and logs the I10 e2e lines, the native
// checksums and the director's per-round transitions (OnlineBattleLog). With SFXT_ONLINE_ROLLBACK on and Ember's xlive
// loaded, the I9 hooks switch the director's own input exchange off (net/DirectorOverride.hxx) and the battle runs on
// the sidecar's GGPO netplay (Sidecar.cxx), which reads the battle here and reports its figures back for the lines.
namespace sfxt::online {

// Around the game's System::Update (Sidecar.cxx UpdateHook), on the game thread.
void BeforeUpdate(void* system);
void AfterUpdate(void* system);
// Once per rendered frame (Sidecar.cxx FrameEndHook): a battle whose System stopped updating has ended (it was
// destroyed, or the game left it on a disconnect), and its over line is logged.
void Tick();
// readPads (thiscall D, Sidecar.cxx ReadPadsHook): the slots SFXT_BOT feeds, D+0x4C & D+0x50 of an online battle
// between Fight and Finish, else 0. On the native netcode the game sends those slots' pads to the other members itself.
// 0 on a GGPO battle: the netplay feeds the bot through GGPO.
uint32_t BotSlots(const void* director);

// SFXT_ONLINE_ROLLBACK (read once, as a number: != 0): GGPO on the online battle. The hooks and the sidecar's netplay
// both go by it.
bool RollbackSwitch();

// SC2, I9: the round reset (C 0x823040) and message (C 0x823600) hooks, inside the sidecar's Detours transaction
// (DllMain). Nothing is attached for a build without OnlineBuild addresses. Each call checks I9's condition itself.
void AttachDirectorHooks();

// The newest Input::Director reset ran under the override (an online battle with rollback on is being set up): the
// MatchStart seed hook seeds such a battle before its GGPO session opens.
bool OverrideOnNewestDirector();

// An online battle under the director override, as the netplay needs it (SC2).
struct RollbackBattle {
	int number = 0;         // the I10 online-battle counter: bslots n
	void* system = nullptr;
	uint32_t localMask = 0; // this machine's human slots as the game's own reset computed them (D+0x4C & D+0x50; 0 watching)
	uint32_t humans = 0;    // D+0x4C
	uint32_t slots = 0;     // D+0x28
	bool spectator = false; // the game set this machine up to watch (D+0x14 before the override cleared it)
};
// The override's battle on this System, from its first Update until its System is gone (a rematch on the same System
// is a new battle with a new number). False otherwise: no battle, an offline one, or one the override did not touch.
bool RollbackBattleOf(void* system, RollbackBattle& out);
// The battle with this number still has its System.
bool RollbackBattleAlive(int number);

// The netplay's side of a GGPO battle's I10 lines: its start line once the plan is decided (before that the members'
// roles are not known; a battle whose plan never opens a session logs it with what is known at its end), and the
// figures its summary line takes (sent as they change: the summary is logged when the match is counted, which may be
// before the netplay ends).
void LogGgpoStart(int number, int members, const std::vector<int>& machines, const std::vector<int>& spectators, int delay);
void ReportGgpo(int number, const GgpoTotals& totals);

} // namespace sfxt::online
