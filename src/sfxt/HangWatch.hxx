#pragma once

// The hang watchdog (FRaccie's Bugsink #4: 25 "the game thread is stuck" events whose cause could not be told): a thread
// of its own that looks at the game thread's heartbeat (game/FramePart) once a second. The game thread is stuck when, for
// 5 s, it has stayed inside one battle update or reached no frame end after its first one. Once per stall it suspends
// the game thread, copies its registers and stack, resumes it, and logs
//   hang: game thread stuck for 5 s at <module+offset> in <frame part>[ (netplay: <phase>)]; updates N, frame ends M; registers
//   hang:   [esp+x] <module+offset>   (the code addresses on the stack: which code called in)
// the frame part saying whether a battle update (under a room's match: a rollback step), the netplay poll, the frame
// limiter, Ember's tick (the runtime and the helper's I/O) or the overlay's draw was running. A logger only: it never
// ends or changes the game (a first update of several seconds on a slow machine is logged, not stopped).

namespace sfxt::hang {

// The room match's battle phase as a name for the line ("running", "finished"...), or null outside one. Called on the
// watchdog's thread: it must read only what its owner publishes for other threads (RoomBattle's atomic phase).
using BattlePhaseName = const char* (*)();

// Starts the watchdog thread, once, from DllMain.
void Start(BattlePhaseName battlePhase);

} // namespace sfxt::hang
