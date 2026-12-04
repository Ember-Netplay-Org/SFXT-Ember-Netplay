// A costume's picture from the drawn frame (PreviewCapture.hxx).
#include "preview/PreviewCapture.hxx"

#include "preview/LookFit.hxx"

#include <windows.h>
#include <d3d9.h>

#include <cstring>
#include <memory>
#include <string>

namespace sfxt::preview {

namespace {

struct Release {
	void operator()(IUnknown* object) const { object->Release(); }
};
template <class T> using Com = std::unique_ptr<T, Release>;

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

} // namespace

std::optional<Bgra> ReadFrame(IDirect3DDevice9* device, std::string* why)
{
	return ReadBackBuffer(device, why);
}

std::optional<Bgra> TakeLookSource(IDirect3DDevice9* device, std::string* why)
{
	const std::optional<Bgra> frame = ReadBackBuffer(device, why);
	if (!frame) return std::nullopt;
	const std::optional<Rect> box = PlaceBox(kSourceBox, frame->width, frame->height);
	if (!box) {
		*why = "the model's box is outside the " + std::to_string(frame->width) + "x" + std::to_string(frame->height) + " frame";
		return std::nullopt;
	}
	return Shrink(Crop(*frame, *box), kSourceHeight);
}

} // namespace sfxt::preview
