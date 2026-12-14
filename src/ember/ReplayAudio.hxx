#pragma once

#include "game/PortAddresses.hxx"

namespace sfxt::game { class HookSet; }

namespace sfxte::video::audio {

// Install once at boot. The game thread starts/stops a clip; Atom sends
// the PCM directly to the encoder on its own threads.
void Attach(sfxt::game::HookSet& hooks, const sfxt::game::PortAddresses::Audio& sites);
void Begin();
bool End();

} // namespace sfxte::video::audio
