#pragma once

#include <cstdint>
#include <vector>

#include "OnlineBattleLog.hxx"

// The game's online battles as the sidecar sees them (BUILD_PLAN §3 SC3, SC2): on each new battle System it finds the
// Input::Director (OnlineBuild::inputDirectorVftable, D = [director + 0x54]) and logs the I10 e2e lines and the
// director's per-round transitions (OnlineBattleLog). With Ember's xlive loaded, the I9 hooks switch every online
// battle's own input exchange off (net/DirectorOverride.hxx; no switch) and the battle runs on the sidecar's GGPO
// netplay (Sidecar.cxx), which reads the battle here and reports its figures back for the lines. An online battle never
// runs on the game's own delay/lockstep netcode: one whose GGPO session cannot open is cancelled (Sidecar.cxx).
namespace sfxt::online {

// Around the game's System::Update (Sidecar.cxx UpdateHook), on the game thread.
void BeforeUpdate(void* system);
void AfterUpdate(void* system);
// Once per rendered frame (Sidecar.cxx FrameEndHook): a battle whose System stopped updating has ended (it was
// destroyed, or the game left it on a disconnect), and its over line is logged.
void Tick();
// SC2, I9: the round reset (C 0x823040) and message (C 0x823600) hooks, inside the sidecar's Detours transaction
// (DllMain). Nothing is attached for a build without OnlineBuild addresses. Each call checks I9's condition itself: an
// online director and Ember's xlive.
void AttachDirectorHooks();

// The newest Input::Director reset ran under the override (an online battle is being set up): the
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

// A cancelled online battle (its GGPO session cannot open; no fallback to the game's own netcode): on the game thread,
// inside its System's Update and before the original, mark its match decided with no winner and leave its current scene,
// so the game's own end runs (XSessionEnd, then Transit Next back to the Endless lobby). Once per battle. False when the
// System has no Progress or scene flow (nothing written: the caller holds the battle on zero input).
bool EndBattleNoContest(void* system);

// The netplay's side of a GGPO battle's I10 lines: its start line once the plan is decided (before that the members'
// roles are not known; a battle whose plan never opens a session logs it with what is known at its end), and the
// figures its summary line takes (sent as they change: the summary is logged with the battle's over line, once its
// result is final or its session is gone).
void LogGgpoStart(int number, int members, const std::vector<int>& machines, const std::vector<int>& spectators, int delay);
void ReportGgpo(int number, const GgpoTotals& totals);
// Sidecar.cxx: this online battle's frames still run under GGPO, so a rollback can still take back what the last frame
// showed. False once the frame that decided its result is final (net::BattleTeardown's stop), or its session is gone
// and the rest of the battle is local. Game thread, called with OnlineBattle's lock held: it takes no lock itself (the
// sidecar's online lock is taken before that one elsewhere).
bool ResultCanRollBack(int number);

} // namespace sfxt::online
