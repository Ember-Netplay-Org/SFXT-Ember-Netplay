// The preview capture's Direct3D half (PreviewCapture.hxx): the back buffer read back, the files written.
#include "preview/PreviewCapture.hxx"

#include "preview/PreviewImage.hxx"

#include "sfxt/Instance.hxx"
#include "sfxt/PolledFile.hxx"
#include "sfxt/Sfxt.hxx"

#include <windows.h>
#include <d3d9.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>

namespace sfxt::preview {

namespace {

struct Release {
	void operator()(IUnknown* object) const { object->Release(); }
};
template <class T> using Com = std::unique_ptr<T, Release>;

double Milliseconds(LARGE_INTEGER from)
{
	LARGE_INTEGER now, frequency;
	QueryPerformanceCounter(&now);
	QueryPerformanceFrequency(&frequency);
	return 1000.0 * static_cast<double>(now.QuadPart - from.QuadPart) / static_cast<double>(frequency.QuadPart);
}

LARGE_INTEGER Now()
{
	LARGE_INTEGER now;
	QueryPerformanceCounter(&now);
	return now;
}

// The device's back buffer as the game finished it: resolved first when it is multisampled, then copied to system memory.
// Only the two 32-bit formats a D3D9 game's back buffer has in practice; the reason in *why otherwise.
std::optional<Bgra> ReadBackBuffer(IDirect3DDevice9* device, std::string* why)
{
	const auto fail = [why](std::string reason) {
		*why = std::move(reason);
		return std::optional<Bgra>();
	};
	IDirect3DSurface9* raw = nullptr;
	if (FAILED(device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &raw))) return fail("GetBackBuffer failed");
	Com<IDirect3DSurface9> back(raw);
	D3DSURFACE_DESC desc;
	back->GetDesc(&desc);
	if (desc.Format != D3DFMT_X8R8G8B8 && desc.Format != D3DFMT_A8R8G8B8)
		return fail("back buffer format " + std::to_string(static_cast<int>(desc.Format)) + " is not 32-bit RGB");
	Com<IDirect3DSurface9> resolved;
	IDirect3DSurface9* source = back.get();
	if (desc.MultiSampleType != D3DMULTISAMPLE_NONE) {
		if (FAILED(device->CreateRenderTarget(desc.Width, desc.Height, desc.Format, D3DMULTISAMPLE_NONE, 0, FALSE, &raw, nullptr)))
			return fail("CreateRenderTarget failed");
		resolved.reset(raw);
		if (FAILED(device->StretchRect(back.get(), nullptr, resolved.get(), nullptr, D3DTEXF_NONE)))
			return fail("StretchRect failed");
		source = resolved.get();
	}
	if (FAILED(device->CreateOffscreenPlainSurface(desc.Width, desc.Height, desc.Format, D3DPOOL_SYSTEMMEM, &raw, nullptr)))
		return fail("CreateOffscreenPlainSurface failed");
	Com<IDirect3DSurface9> copy(raw);
	if (FAILED(device->GetRenderTargetData(source, copy.get()))) return fail("GetRenderTargetData failed");
	D3DLOCKED_RECT locked;
	if (FAILED(copy->LockRect(&locked, nullptr, D3DLOCK_READONLY))) return fail("LockRect failed");
	Bgra frame{static_cast<int>(desc.Width), static_cast<int>(desc.Height),
	           std::vector<std::uint8_t>(static_cast<std::size_t>(desc.Width) * desc.Height * 4)};
	for (UINT y = 0; y < desc.Height; ++y)
		memcpy(frame.pixels.data() + static_cast<std::size_t>(y) * desc.Width * 4, static_cast<const std::uint8_t*>(locked.pBits) + y * locked.Pitch,
		       static_cast<std::size_t>(desc.Width) * 4);
	copy->UnlockRect();
	return frame;
}

bool WritePng(const Bgra& picture, const std::wstring& file)
{
	const std::vector<std::uint8_t> png = EncodePng(picture);
	std::ofstream out(std::filesystem::path(file), std::ios::binary);
	out.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
	return !png.empty() && out.good();
}

// The command being carried out: its next shot, and when it was taken.
struct Burst {
	CaptureCommand command;
	int shot = 0;
	int waitFrames = 0;
	LARGE_INTEGER started{};
};
std::optional<Burst> s_burst;

void Shoot(IDirect3DDevice9* device, Burst& burst)
{
	const CaptureCommand& command = burst.command;
	const bool last = burst.shot + 1 == command.count;
	const std::wstring folder = instance::DataPath(L"previews");
	const std::wstring stem = folder + L"\\" + std::wstring(command.name.begin(), command.name.end()) +
	                          (command.count > 1 ? L"-" + std::to_wstring(burst.shot + 1) : std::wstring());
	const LARGE_INTEGER t0 = Now();
	const double sinceCommandMs = Milliseconds(burst.started);
	std::string why;
	const std::optional<Bgra> frame = ReadBackBuffer(device, &why);
	const double readMs = Milliseconds(t0);
	if (!frame) {
		Log("preview: %s: the frame could not be read (%s)", command.name.c_str(), why.c_str());
		return;
	}
	const std::optional<Rect> box = PlaceBox(command.box, frame->width, frame->height);
	if (!box) {
		Log("preview: %s: the box is outside the %dx%d frame", command.name.c_str(), frame->width, frame->height);
		return;
	}
	const LARGE_INTEGER t1 = Now();
	const Bgra thumbnail = Shrink(Crop(*frame, *box), kThumbnailHeight);
	std::error_code ignored;
	std::filesystem::create_directories(std::filesystem::path(folder), ignored);
	const bool wrote = WritePng(thumbnail, stem + L".png") && (!last || WritePng(*frame, stem + L"-full.png"));
	Log("preview: %s %d/%d at %.0f ms: frame %dx%d, read %.1f ms, box %dx%d at %d,%d -> %dx%d, crop+encode+write %.1f ms%s",
	    command.name.c_str(), burst.shot + 1, command.count, sinceCommandMs, frame->width, frame->height, readMs,
	    box->width, box->height, box->x, box->y, thumbnail.width, thumbnail.height, Milliseconds(t1), wrote ? "" : ", NOT WRITTEN");
}

void CaptureFrame(IDirect3DDevice9* device)
{
	static PolledFile commands(L"capture.txt");
	if (!s_burst) {
		const std::optional<std::string> text = commands.Take();
		if (!text) return;
		std::optional<CaptureCommand> command = ParseCaptureCommand(*text);
		if (!command) {
			Log("preview: capture.txt not understood: %s", text->c_str());
			return;
		}
		s_burst = Burst{std::move(*command), 0, 0, Now()};
	}
	if (s_burst->waitFrames-- > 0) return;
	Shoot(device, *s_burst);
	s_burst->waitFrames = s_burst->command.every - 1;
	if (++s_burst->shot == s_burst->command.count) s_burst.reset();
}

} // namespace

FrameHook CaptureFrameHook()
{
	const char* on = getenv("SFXT_PREVIEW_CAPTURE");
	return on && atoi(on) ? &CaptureFrame : nullptr;
}

} // namespace sfxt::preview
