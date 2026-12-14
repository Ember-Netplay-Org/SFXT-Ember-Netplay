// SFxT Ember's replay video capture (ReplayVideo.hxx): the game thread arms
// an export, captures each presented back buffer as NV12 after Ember's
// caption overlay, and sends the pictures to the encoder process through the
// library's video link (platform/VideoLink.hxx). The D3D9 conversion is the
// library's FrameGrab, reading the back buffer directly. Device resets arrive through
// Stop(true) (SfxtOverlay::BeforeReset), which also releases the grab's
// default-pool surfaces before the device is reset.
#include "ember/ReplayVideo.hxx"
#include "ember/ReplayAudio.hxx"

#include "common/ProductIdentity.hxx"
#include "common/install_paths.hxx"
#include "platform/FrameGrab.hxx"
#include "platform/VideoLink.hxx"

#include <windows.h>
#include <d3d9.h>

#include <spdlog/spdlog.h>

#include <atomic>
#include <string>


namespace {

namespace grab = sf4e::platform::grab;
namespace link = sf4e::platform::videolink;

enum class Mode { Idle, Armed, Recording, Closing, Failed };

Mode s_mode = Mode::Idle;
std::atomic<bool> s_failed{false};
std::filesystem::path s_output;

// The launcher's encoder entry point: the package names it as the product's
// launcher; a development build keeps CMake's SfxtLauncher.exe beside the
// sidecar. Empty asks VideoLink to resolve the product's own launcher.
std::wstring EncoderPath()
{
	wchar_t path[MAX_PATH] = {};
	if (sf4e::install::ResolveInstallFile(ember::Product().launcherExe, path, MAX_PATH)) return path;
	if (sf4e::install::ResolveInstallFile(L"SfxtLauncher.exe", path, MAX_PATH)) return path;
	return {};
}


// Aborts the active export: before the first frame there is no encoder to
// tell, and after it the encoder discards its temporary file. Game thread.
void Abort()
{
	s_failed = true;
	if (s_mode == Mode::Recording) {
		sfxte::video::audio::End();
		grab::Release();
		link::Fail();
		s_mode = Mode::Closing;
	}
	else if (s_mode == Mode::Armed) {
		grab::Release();
		s_mode = Mode::Failed;
	}
	else if (s_mode == Mode::Closing) {
		link::Fail();
	}
}

} // namespace

namespace sfxte::video {

bool Start(const std::filesystem::path& output)
{
	if (output.empty()) return false;
	if (s_mode == Mode::Armed || s_mode == Mode::Recording || s_mode == Mode::Closing) return false;
	grab::Release();
	s_failed = false;
	s_output = output;
	s_mode = Mode::Armed;
	return true;
}

void Frame(IDirect3DDevice9* device)
{
	if (s_mode != Mode::Armed && s_mode != Mode::Recording) return;
	if (!device) {
		spdlog::warn("Replay video: no device for the frame");
		Abort();
		return;
	}
	const HRESULT cooperative = device->TestCooperativeLevel();
	if (cooperative != D3D_OK) {
		spdlog::warn("Replay video: device not ready for a frame ({:#x})", static_cast<unsigned>(cooperative));
		Abort();
		return;
	}
	if (s_mode == Mode::Armed) {
		unsigned width = 0, height = 0;
		if (!grab::Open(device, width, height, grab::Source::BackBuffer)) {
			spdlog::warn("Replay video: no NV12 capture for the back buffer");
			Abort();
			return;
		}
		if (!link::Start(s_output.wstring(), width, height, EncoderPath(), link::Sound::Mixer)) {
			spdlog::warn("Replay video: the encoder process did not start");
			Abort();
			return;
		}
		audio::Begin();
		s_mode = Mode::Recording;
	}
	if (!grab::Grab(device, link::Send)) {
		spdlog::warn("Replay video: the frame could not be captured");
		Abort();
	}
}

void Stop(bool discard)
{
	if (s_mode == Mode::Armed) {
		// No frame was captured, so no encoder was started and no file was
		// reserved; Poll reports the terminal failure.
		Abort();
		return;
	}
	if (s_mode == Mode::Recording) {
		if (discard) Abort();
		else {
			grab::Release();
			if (audio::End()) link::Stop();
			else {
				spdlog::warn("Replay video: no complete game audio stream");
				link::Fail();
			}
			s_mode = Mode::Closing;
		}
		return;
	}
	if (discard && s_mode == Mode::Closing) Abort();
}

Result Poll()
{
	switch (s_mode) {
	case Mode::Armed:
	case Mode::Recording:
		return Result::Pending;
	case Mode::Failed:
		s_mode = Mode::Idle;
		return Result::Failed;
	case Mode::Closing: {
		const link::Result result = link::Poll();
		if (result == link::Result::Pending) return Result::Pending;
		s_mode = Mode::Idle;
		if (result == link::Result::Done) {
			s_failed = false;
			spdlog::info("Replay video: the clip was saved");
			return Result::Done;
		}
		s_failed = true;
		spdlog::warn("Replay video: the capture did not make a clip");
		return Result::Failed;
	}
	case Mode::Idle:
	default:
		return Result::Failed;
	}
}

bool Failed()
{
	return s_failed.load();
}

} // namespace sfxte::video
