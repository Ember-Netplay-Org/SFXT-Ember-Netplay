#pragma once

#include <filesystem>
#include <string>
#include <vector>

struct IDirect3DDevice9;

// SFxT Ember's replay video: the game's end of the video export, its
// concatenation, and the API the replay layer and workers call. The encoder
// runs in a separate process (the Launcher started with --encode-video:
// platform/VideoLink.hxx, VideoLinkServe.hxx, VideoEncoder.hxx), which keeps
// the encoder's memory out of the 32-bit game. ReplayAudio feeds SFxT's
// own mix before XAudio2, even in the background. The game captures presented
// back buffers as NV12 (platform/FrameGrab.hxx) and copies them into the
// link's shared slots; the encoder writes a temporary MP4 and publishes it
// under the requested name only when it holds a video, so a failed export
// never overwrites an earlier one.
//
// The capture and the encoder link run on the game thread (Start, Frame, Stop
// and Poll are called there; Combine is synchronous and meant for a worker).
// Poll never waits for the encoder process: it reports Pending while the
// capture is active or the process closes its file, then Done or Failed once
// and returns to idle, so the next Start is accepted.
namespace sfxte::video {

enum class Result { Pending, Done, Failed };

// Output names relative to the recording's stem. A numbered game is one
// segment of a recording containing rematches.
inline std::filesystem::path GameFile(const std::filesystem::path& stem, std::size_t game)
{
	if (!game) return stem.native() + L".mp4";
	return stem.native() + L" - Game " + std::to_wstring(game) + L".mp4";
}
inline std::filesystem::path PlaylistFile(const std::filesystem::path& stem)
{
	return stem.native() + L" - Playlist.mp4";
}

// Arms an export into output (.mp4). The encoder is not started and nothing is
// reserved until the first presented frame after Start, when its picture size
// is known. False, doing nothing, while a capture is armed, recording or
// closing; a terminal Failed state left by a failed Start/Stop is replaced.
// Game thread.
bool Start(const std::filesystem::path& output);

// Captures one presented back buffer for the armed or recording export, after
// Ember's caption overlay has been drawn into it. Does nothing when idle,
// closing or failed. The first frame opens the NV12 capture and starts the
// encoder process; a missing back buffer, lost device, unsupported format or
// failed capture fails the export cleanly (the encoder discards its temporary
// file and Poll ends Failed). Game thread.
void Frame(IDirect3DDevice9* device);

// Stops the capture: discard true asks the encoder to drop the video and
// writes nothing under output, false asks it to close and publish the video.
// Before the first frame no encoder was started, so either call leaves a
// terminal Failed result for Poll. A device reset calls Stop(true) before the
// device's default-pool resources go, so a reset fails the export cleanly.
// Game thread.
void Stop(bool discard);

// Asynchronous finalization: Pending while recording or while the encoder
// process closes the file, then Done (the video is under output) or Failed
// (no file was written and any earlier output is untouched). The final result
// is returned once and the capture returns to idle; Poll while idle returns
// Failed. Never blocks on the encoder process. Game thread.
Result Poll();

// True from a capture failure (a lost or reset device, a failed frame grab or
// encoder start, or Stop before any frame was captured) until the next Start,
// also while the encoder process is still closing and before Poll reports the
// terminal Failed. False while idle or recording normally. Any thread.
bool Failed();

// Concatenates compatible generated MP4 clips in order into output, keeping
// each clip's audio and video and their timing, on a worker thread
// (synchronous; do not call on the game thread). Every input must be readable
// and compatible (same codecs, picture size, frame rate, audio format); any
// failure returns false without changing output. The result is written beside
// output under a temporary name and renamed over output only once complete,
// so a good existing output survives a failed combine.
bool Combine(const std::vector<std::filesystem::path>& clips, const std::filesystem::path& output);

}
