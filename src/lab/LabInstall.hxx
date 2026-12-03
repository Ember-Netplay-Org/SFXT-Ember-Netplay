#pragma once

// The in-game lab's one entry for the composition root that owns the process (src/sfxt/Sidecar.cxx today): install the
// rollback core's lab for this process (lab/SyncTestLab.hxx). Kept apart from SyncTestLab.hxx so the caller sees none of
// the core's headers (the sidecar has its own copies of some of them, under the same names).

#include <filesystem>
#include <string>

#include "lab/LabOptions.hxx"
#include "netplay/NetplayLog.hxx"

namespace sfxt::lab {

// True once for each battle the lab is to own (the caller's forced Versus).
using TakeLabBattle = bool (*)();
// The port base's per-match reset (the guests' caches), called after every match's start (BattlePatches).
using MatchStarted = void (*)();

// The lab installed for this process: its hooks verified and committed in one transaction, the battle driver registered;
// it lives for the process. False when the exe is not one we know or the hooks did not go in (the reason in *why; the
// game then runs unhooked by the core). `dataDir` takes the state dumps and the screenshot handshake.
bool InstallSyncTestLab(const LabOptions& options, netplay::LogSink log, TakeLabBattle takeLabBattle, MatchStarted matchStarted,
                        std::filesystem::path dataDir, std::string* why);

} // namespace sfxt::lab
