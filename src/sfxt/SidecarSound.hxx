// Battle sounds in netplay (net/SoundStubs.hxx), the sidecar's part (SidecarSound.cxx): the Actor's sound hooks, the
// stubs a netplay simulated frame plays and the ring of their saved states. Sidecar.cxx turns the stubs on around the
// simulated update (SoundFrame), saves and restores them with each GGPO frame and calls SyncSounds after each frame.
#pragma once

#include <array>

#include "net/SoundStubs.hxx"

namespace sfxt {

extern bool g_resimulating; // Sidecar.cxx: a rollback replays frames
bool SoundNetplayOpen();    // Sidecar.cxx: a netplay battle or an online session is open

extern bool g_soundLog;                        // SFXT_SOUND_LOG
extern int g_soundFrame, g_introSoundFrames;   // the frame number a stub records (NetSimUpdate sets it)
extern bool g_soundFight;                      // g_soundFrame is a GGPO frame (else a count of the frames before FIGHT)
extern net::SoundStubs g_sounds;
extern std::array<net::SoundStubState, 128> g_stubRing; // the stubs' state saved with each GGPO frame
using SoundFrame = net::SoundStubs::Frame;

// This build's voices are part of the sim (the voice human test and the cue sheets ported: Community; Steam not yet):
// its sim then differs from a build's without them, so the room fingerprint names it and the sums hash the voice draws.
bool VoicesInSim();
// A build with the voice columns whose human test did not patch: its stub ends and voice chain still run, so its sim is
// neither a stock one's nor a patched one's (the fingerprint says ";sim=unpatched").
bool VoicePatchFailed();
void AttachSounds();      // inside the sidecar's Detours transaction
void ResetSounds();       // a new battle
void SyncSounds();        // after a netplay frame and any rollback before it
void EndNetplaySounds();  // the battle's netplay ended, the rest of it is local
void SoundsRestored(int frame); // a rollback restored this frame: the outside calls made in it or after it are undone
void AuditNativeSounds(); // SFXT_SOUND_LOG: after a frame the sidecar does not step
// Sidecar.cxx. SFXT_SOUND_HOLD=1: the newest frame whose inputs GGPO has from every player (a sound of a later frame
// waits for it; a spectator's frames are all confirmed ones); INT_MAX when sounds are not held or GGPO cannot tell.
int HeldSoundFrame();

} // namespace sfxt
