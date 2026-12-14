// SFxT's Atom output is clocked by its own 48 kHz mixer. Capture the exact
// span accepted by its interleaver, before XAudio2 or the Windows mixer.
#include "ember/ReplayAudio.hxx"
#include "ember/ReplayPcm.hxx"
#include "game/HookSet.hxx"
#include "platform/VideoLink.hxx"
#include "platform/VideoLinkProtocol.hxx"

#include <windows.h>
#include <intrin.h>
#include <algorithm>
#include <atomic>
#include <mutex>

namespace sfxte::video::audio {
namespace {
namespace link = sf4e::platform::videolink;
using Convert = int(__cdecl*)(int, float**, int, int, float*, unsigned);
using Background = int(__thiscall*)(void*);
Convert convert;
Background background;
const void* voiceReturn;

// Atom may finish a block on the submitting thread. Serialize the writers
// with clip changes, never with the encoder or the video frame loop.
std::mutex gate;
std::atomic<bool> capturing{false};
bool failed;

int __fastcall BackgroundForVoice(void* app, void*)
{
	// Only the voice update's gain decision changes. Input, display, pausing
	// and every other consumer of the real window state keep their answer.
	if (_ReturnAddress() == voiceReturn && capturing.load()) return 0;
	return background(app);
}

int __cdecl Interleave(int channels, float** planes, int count, int stride, float* output, unsigned bytes)
{
	const int frames = convert(channels, planes, count, stride, output, bytes);
	if (frames <= 0 || !capturing.load()) return frames;
	std::lock_guard lock(gate);
	if (!capturing.load()) return frames;
	if (channels != 6 || !WriteMix(link::Mixer(), planes, static_cast<unsigned>(frames))) failed = true;
	// The recording owns this audio. Keep the device clock running but do
	// not play a background match through the user's speakers.
	std::fill_n(output, frames * stride, 0.f);
	return frames;
}
} // namespace

void Attach(sfxt::game::HookSet& hooks, const sfxt::game::PortAddresses::Audio& sites)
{
	const void* image = sfxt::game::MainImage();
	convert = reinterpret_cast<Convert>(sfxt::game::Resolve(sites.interleave.va, image));
	background = reinterpret_cast<Background>(sfxt::game::Resolve(sites.background.va, image));
	voiceReturn = sfxt::game::Resolve(sites.voiceReturn.va, image);
	hooks.Attach(reinterpret_cast<void**>(&convert), reinterpret_cast<void*>(&Interleave), "audio.interleave", sites.interleave.prologue);
	hooks.Attach(reinterpret_cast<void**>(&background), reinterpret_cast<void*>(&BackgroundForVoice), "audio.background", sites.background.prologue);
}

void Begin()
{
	std::lock_guard lock(gate);
	failed = false;
	capturing.store(true);
}

bool End()
{
	std::lock_guard lock(gate);
	capturing.store(false);
	return link::Mixer().written != 0 && !failed;
}

} // namespace sfxte::video::audio
