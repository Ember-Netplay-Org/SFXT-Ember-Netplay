// A costume's sources from the drawn frames (PreviewCapture.hxx).
#include "preview/PreviewCapture.hxx"

#include "preview/Com.hxx"
#include "preview/CutOut.hxx"
#include "preview/LookFit.hxx"

#include <windows.h>
#include <d3d9.h>

#include <cstring>
#include <memory>
#include <string>

namespace sfxt::preview {

namespace {

// `area` of a frame at the stored size, or none when the area is outside it.
std::optional<Bgra> SourceOf(const Bgra& frame, const ViewerBox& area)
{
	const std::optional<Rect> box = PlaceBox(area, frame.width, frame.height);
	if (!box) return std::nullopt;
	return Shrink(Crop(frame, *box), kSourceHeight);
}

} // namespace

std::optional<Bgra> ReadSurface(IDirect3DDevice9* device, IDirect3DSurface9* surface, std::string* why)
{
	const auto fail = [why](std::string reason) {
		*why = std::move(reason);
		return std::optional<Bgra>();
	};
	D3DSURFACE_DESC desc;
	surface->GetDesc(&desc);
	if (desc.Format != D3DFMT_X8R8G8B8 && desc.Format != D3DFMT_A8R8G8B8)
		return fail("format " + std::to_string(static_cast<int>(desc.Format)) + " is not 32-bit RGB");
	IDirect3DSurface9* raw = nullptr;
	Com<IDirect3DSurface9> resolved;
	IDirect3DSurface9* source = surface;
	if (desc.MultiSampleType != D3DMULTISAMPLE_NONE) {
		if (FAILED(device->CreateRenderTarget(desc.Width, desc.Height, desc.Format, D3DMULTISAMPLE_NONE, 0, FALSE, &raw, nullptr)))
			return fail("CreateRenderTarget failed");
		resolved.reset(raw);
		if (FAILED(device->StretchRect(surface, nullptr, resolved.get(), nullptr, D3DTEXF_NONE))) return fail("StretchRect failed");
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

std::optional<Bgra> ReadFrame(IDirect3DDevice9* device, std::string* why)
{
	IDirect3DSurface9* raw = nullptr;
	if (FAILED(device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &raw))) {
		*why = "GetBackBuffer failed";
		return std::nullopt;
	}
	const Com<IDirect3DSurface9> back(raw);
	return ReadSurface(device, back.get(), why);
}

LookGrab::~LookGrab()
{
	if (armed_) twobackdrops::Cancel();
}

LookGrab::Progress LookGrab::Frame(IDirect3DDevice9* device)
{
	if (!started_) {
		started_ = true;
		const std::optional<Bgra> frame = ReadFrame(device, &failure_);
		std::optional<Bgra> walled = frame ? SourceOf(*frame, kSourceBox) : std::nullopt;
		if (!walled) {
			if (frame) failure_ = "the model's box is outside the " + std::to_string(frame->width) + "x" + std::to_string(frame->height) + " frame";
			return Progress::Failed;
		}
		sources_.walled = std::move(*walled);
		if (style_ == LookStyle::Wall) return Progress::Done;
		twobackdrops::Arm(device);
		armed_ = true;
		return Progress::Waiting;
	}
	twobackdrops::Taken taken = twobackdrops::Take();
	if (std::holds_alternative<twobackdrops::Waiting>(taken)) return Progress::Waiting;
	armed_ = false;
	if (std::string* why = std::get_if<std::string>(&taken)) {
		sources_.noCutOut = std::move(*why);
		return Progress::Done;
	}
	const twobackdrops::Grabbed& grabbed = std::get<twobackdrops::Grabbed>(taken);
	drawn_ = grabbed.drawn;
	const std::optional<Bgra> black = SourceOf(grabbed.frames.black, kCutOutBox), white = SourceOf(grabbed.frames.white, kCutOutBox),
	                          finished = SourceOf(grabbed.frames.finished, kCutOutBox);
	if (!black || !white || !finished) sources_.noCutOut = "the cut-out's box is outside the frame";
	else if (!(sources_.cutOut = SolveCutOut(*black, *white, *finished))) sources_.noCutOut = "the scene and the finished frame differ in size";
	return Progress::Done;
}

} // namespace sfxt::preview
