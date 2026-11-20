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
// A game shared_ptr {object, counter} a getter filled: its object, with the reference given back at once where this
// build has the release (Community) and another reference holds it (use count > 1); else kept, as Beta 13 did (Steam
// always), and the battle's first such one logged (`sound: kept the only reference to <what> at <ptr>`). The caller
// caches the raw pointer for the battle.
unsigned char* SharedObject(void* (&shared)[2], const char* what); // unsigned char: BYTE
// The fighter's voice component (0x4FC680, Community; nullptr on a build without it), by SharedObject.
unsigned char* VoiceComponentOf(void* fighter);
void ResetSounds();       // a new battle
void SyncSounds();        // after a netplay frame and any rollback before it
void EndNetplaySounds();  // the battle's netplay ended, the rest of it is local

} // namespace sfxt
