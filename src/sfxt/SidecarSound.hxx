// Battle sounds in netplay (net/SoundStubs.hxx), the sidecar's part (SidecarSound.cxx): the Actor's sound hooks, the
// stubs a netplay simulated frame plays and the ring of their saved states. Sidecar.cxx turns the stubs on around the
// simulated update (SoundFrame), saves and restores them with each GGPO frame and calls SyncSounds after each frame.
#pragma once

#include <array>

#include "net/SoundStubs.hxx"

namespace sfxt {

extern bool g_resimulating; // Sidecar.cxx: a rollback replays frames
bool SoundNetplayOpen();    // Sidecar.cxx: a netplay battle or an online session is open
int SoundLocalSeat();      // Sidecar.cxx: this machine's seat in the online battle (the log's)

extern bool g_soundLog;                        // SFXT_SOUND_LOG
extern int g_soundFrame, g_introSoundFrames;   // the frame number a stub records (NetSimUpdate sets it)
extern net::SoundStubs g_sounds;
extern std::array<net::SoundStubState, 128> g_stubRing; // the stubs' state saved with each GGPO frame
using SoundFrame = net::SoundStubs::Frame;

void AttachSounds();      // inside the sidecar's Detours transaction
void ResetSounds();       // a new battle
void SyncSounds();        // after a netplay frame and any rollback before it
void EndNetplaySounds();  // the battle's netplay ended, the rest of it is local

} // namespace sfxt
