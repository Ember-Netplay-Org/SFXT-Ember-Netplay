#pragma once

#include <cstdint>

// The game's online battles as the sidecar sees them on the native netcode (BUILD_PLAN §3 SC3): on each new battle
// System it finds the Input::Director (OnlineBuild::inputDirectorVftable, D = [director + 0x54]) and logs the I10 e2e
// lines, the native checksums and the director's per-round transitions (OnlineBattleLog). It only reads the director;
// the I9 overrides come with SC2.
namespace sfxt::online {

// Around the game's System::Update (Sidecar.cxx UpdateHook), on the game thread.
void BeforeUpdate(void* system);
void AfterUpdate(void* system);
// Once per rendered frame (Sidecar.cxx FrameEndHook): a battle whose System stopped updating has ended (it was
// destroyed, or the game left it on a disconnect), and its over line is logged.
void Tick();
// readPads (thiscall D, Sidecar.cxx ReadPadsHook): the slots SFXT_BOT feeds, D+0x4C & D+0x50 of an online battle
// between Fight and Finish, else 0. On the native netcode the game sends those slots' pads to the other members itself.
uint32_t BotSlots(const void* director);

} // namespace sfxt::online
