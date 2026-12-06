// The two-backdrop grab (TwoBackdrops.hxx).
#include "preview/TwoBackdrops.hxx"

#include "preview/Com.hxx"
#include "preview/PreviewCapture.hxx"
#include "game/HookSet.hxx"

#include <windows.h>
#include <d3d9.h>

#include <algorithm>
#include <array>
#include <optional>

namespace sfxt::preview::twobackdrops {

namespace {

using SetRenderTargetFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, DWORD, IDirect3DSurface9*);
using DrawFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, D3DPRIMITIVETYPE, UINT, UINT);
using DrawIndexedFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, D3DPRIMITIVETYPE, INT, UINT, UINT, UINT, UINT);
using DrawUpFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, D3DPRIMITIVETYPE, UINT, const void*, UINT);
using DrawIndexedUpFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, D3DPRIMITIVETYPE, UINT, UINT, UINT, const void*, D3DFORMAT,
	const void*, UINT);
// IDirect3DDevice9's SetRenderTarget, DrawPrimitive, DrawIndexedPrimitive, DrawPrimitiveUP, DrawIndexedPrimitiveUP.
constexpr int kSetRenderTargetSlot = 37, kDrawSlot = 81, kDrawIndexedSlot = 82, kDrawUpSlot = 83, kDrawIndexedUpSlot = 84;
// Ember's targets' multisampling, the first the device has for the scene's format and a depth buffer.
constexpr std::array kSampleCounts = {D3DMULTISAMPLE_4_SAMPLES, D3DMULTISAMPLE_2_SAMPLES};
constexpr D3DFORMAT kDepthFormat = D3DFMT_D24S8;
constexpr DWORD kMaxTargets = 4;

// The device's own functions (the trampolines once hooked): Ember's draws and target switches go through them.
SetRenderTargetFn s_setRenderTarget;
DrawFn s_draw;
DrawIndexedFn s_drawIndexed;
DrawUpFn s_drawUp;
DrawIndexedUpFn s_drawIndexedUp;

// One of Ember's targets: colour and depth, multisampled alike, cleared to `ground` before its first draw.
struct Target {
	Com<IDirect3DSurface9> colour, depth;
	D3DCOLOR ground = 0;
	bool cleared = false;
};

// Where the grab is: each phase is left in the order written, or for Failed.
enum class Phase {
	Off,       // nothing armed: every draw as it is
	Learning,  // the frame before: the scene target is learnt
	Backdrop,  // the grabbed frame, before the scene's first depth-tested draw: its draws are left out
	Figure,    // from that draw on: each also drawn into Ember's two targets
	Composite, // the scene target left (Ember's targets read): waiting for the composite on the back buffer
	Done,      // the back buffer read
	Failed,    // `failure` says why
};

struct Grab {
	Phase phase = Phase::Off;
	// The target of the learning frame's last depth-tested draw. Compared, and used only while it is the bound target:
	// a reference held across frames would make the game's next device reset fail.
	IDirect3DSurface9* scene = nullptr;
	DWORD targetSlots = 1; // the device's simultaneous render targets
	Target black, white;
	std::optional<Bgra> blackRead, whiteRead, finished;
	std::string failure;
	Counts counts;
};
Grab s_grab;

// The surface the device draws into now, or its back buffer: compared, never kept (the device holds them).
IDirect3DSurface9* BoundTarget(IDirect3DDevice9* device)
{
	IDirect3DSurface9* target = nullptr;
	device->GetRenderTarget(0, &target);
	if (target) target->Release();
	return target;
}

IDirect3DSurface9* BackBuffer(IDirect3DDevice9* device)
{
	IDirect3DSurface9* back = nullptr;
	device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &back);
	if (back) back->Release();
	return back;
}

bool DepthTested(IDirect3DDevice9* device)
{
	DWORD z = D3DZB_FALSE;
	device->GetRenderState(D3DRS_ZENABLE, &z);
	return z != D3DZB_FALSE;
}

void Fail(std::string why)
{
	s_grab.phase = Phase::Failed;
	s_grab.failure = std::move(why);
}

// The most samples the device has for `format` with a depth buffer beside it.
D3DMULTISAMPLE_TYPE SampleCount(IDirect3DDevice9* device, D3DFORMAT format)
{
	IDirect3D9* raw = nullptr;
	D3DDEVICE_CREATION_PARAMETERS created{};
	if (FAILED(device->GetDirect3D(&raw)) || FAILED(device->GetCreationParameters(&created))) return D3DMULTISAMPLE_NONE;
	const Com<IDirect3D9> d3d(raw);
	for (const D3DMULTISAMPLE_TYPE samples : kSampleCounts)
		if (SUCCEEDED(d3d->CheckDeviceMultiSampleType(created.AdapterOrdinal, created.DeviceType, format, TRUE, samples, nullptr)) &&
			SUCCEEDED(d3d->CheckDeviceMultiSampleType(created.AdapterOrdinal, created.DeviceType, kDepthFormat, TRUE, samples, nullptr)))
			return samples;
	return D3DMULTISAMPLE_NONE;
}

// Ember's two targets, the scene target's size and format: at the figure's first draw.
bool MakeTargets(IDirect3DDevice9* device)
{
	Grab& g = s_grab;
	D3DSURFACE_DESC scene{};
	g.scene->GetDesc(&scene);
	if (scene.Format != D3DFMT_X8R8G8B8 && scene.Format != D3DFMT_A8R8G8B8) {
		Fail("the scene target's format " + std::to_string(static_cast<int>(scene.Format)) + " is not 32-bit RGB");
		return false;
	}
	const D3DMULTISAMPLE_TYPE samples = SampleCount(device, scene.Format);
	g.counts.samples = static_cast<int>(samples);
	g.counts.sceneSamples = static_cast<int>(scene.MultiSampleType);
	for (auto [target, ground] : {std::pair{&g.black, D3DCOLOR_XRGB(0, 0, 0)}, std::pair{&g.white, D3DCOLOR_XRGB(255, 255, 255)}}) {
		IDirect3DSurface9 *colour = nullptr, *depth = nullptr;
		if (FAILED(device->CreateRenderTarget(scene.Width, scene.Height, scene.Format, samples, 0, FALSE, &colour, nullptr)) ||
			FAILED(device->CreateDepthStencilSurface(scene.Width, scene.Height, kDepthFormat, samples, 0, TRUE, &depth, nullptr))) {
			if (colour) colour->Release();
			Fail("Ember's targets could not be made");
			return false;
		}
		target->colour.reset(colour);
		target->depth.reset(depth);
		target->ground = ground;
	}
	return true;
}

// `draw` drawn into `target` with the game's state, the game's targets, depth buffer, viewport and scissor put back
// after (a target switch resets the viewport and the scissor to the whole target).
template <class F> void DrawInto(IDirect3DDevice9* device, Target& target, F&& draw)
{
	const DWORD slots = s_grab.targetSlots;
	std::array<IDirect3DSurface9*, kMaxTargets> kept{};
	for (DWORD i = 0; i < slots; ++i) device->GetRenderTarget(i, &kept[i]);
	IDirect3DSurface9* keptDepth = nullptr;
	device->GetDepthStencilSurface(&keptDepth);
	D3DVIEWPORT9 viewport{};
	device->GetViewport(&viewport);
	RECT scissor{};
	device->GetScissorRect(&scissor);
	s_setRenderTarget(device, 0, target.colour.get());
	for (DWORD i = 1; i < slots; ++i) s_setRenderTarget(device, i, nullptr); // multisampled targets draw alone
	device->SetDepthStencilSurface(target.depth.get());
	if (!target.cleared) {
		target.cleared = true;
		device->Clear(0, nullptr, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL, target.ground, 1.f, 0);
	}
	device->SetViewport(&viewport);
	device->SetScissorRect(&scissor);
	draw();
	for (DWORD i = 0; i < slots; ++i) s_setRenderTarget(device, i, kept[i]);
	device->SetDepthStencilSurface(keptDepth);
	device->SetViewport(&viewport);
	device->SetScissorRect(&scissor);
	for (IDirect3DSurface9* surface : kept)
		if (surface) surface->Release();
	if (keptDepth) keptDepth->Release();
}

// The game leaves the scene target for the post-processing: Ember's two targets read, and the black one resolved into
// the scene target, which the post-processing reads next.
void LeaveScene(IDirect3DDevice9* device)
{
	Grab& g = s_grab;
	g.phase = Phase::Composite;
	std::string why;
	g.blackRead = ReadSurface(device, g.black.colour.get(), &why);
	g.whiteRead = g.blackRead ? ReadSurface(device, g.white.colour.get(), &why) : std::nullopt;
	if (!g.whiteRead) return Fail("Ember's targets could not be read: " + why);
	D3DSURFACE_DESC scene{};
	g.scene->GetDesc(&scene);
	if (scene.MultiSampleType == D3DMULTISAMPLE_NONE && FAILED(device->StretchRect(g.black.colour.get(), nullptr, g.scene, nullptr, D3DTEXF_NONE)))
		Fail("the figure could not be resolved into the scene target");
}

enum class Draw { AsIs, LeftOut, AlsoOnOurs };

// What becomes of the draw about to be made.
Draw Classify(IDirect3DDevice9* device)
{
	Grab& g = s_grab;
	if (g.phase != Phase::Learning && g.phase != Phase::Backdrop && g.phase != Phase::Figure) return Draw::AsIs;
	IDirect3DSurface9* const target = BoundTarget(device);
	if (g.phase == Phase::Learning) {
		if (target != BackBuffer(device) && DepthTested(device)) g.scene = target;
		return Draw::AsIs;
	}
	if (target != g.scene) return Draw::AsIs;
	if (g.phase == Phase::Backdrop) {
		if (!DepthTested(device)) { // the backdrop: the wall, the name tag's poster, the floor's shade
			++g.counts.backdrop;
			return Draw::LeftOut;
		}
		if (!MakeTargets(device)) return Draw::AsIs;
		g.phase = Phase::Figure;
	}
	++g.counts.figure;
	return Draw::AlsoOnOurs;
}

// After a draw: the first one on the back buffer once the scene is left is the composite; the back buffer is read.
void AfterDraw(IDirect3DDevice9* device)
{
	Grab& g = s_grab;
	if (g.phase != Phase::Composite) return;
	IDirect3DSurface9* const back = BackBuffer(device);
	if (BoundTarget(device) != back) return;
	std::string why;
	g.finished = ReadSurface(device, back, &why);
	if (!g.finished) return Fail("the composite could not be read: " + why);
	g.phase = Phase::Done;
}

template <class F> HRESULT Hooked(IDirect3DDevice9* device, F&& draw)
{
	switch (Classify(device)) {
	case Draw::LeftOut: return D3D_OK;
	case Draw::AlsoOnOurs:
		DrawInto(device, s_grab.black, draw);
		DrawInto(device, s_grab.white, draw);
		break;
	case Draw::AsIs: break;
	}
	const HRESULT result = draw();
	AfterDraw(device);
	return result;
}

HRESULT STDMETHODCALLTYPE SetRenderTargetHook(IDirect3DDevice9* device, DWORD index, IDirect3DSurface9* surface)
{
	const HRESULT result = s_setRenderTarget(device, index, surface);
	if (s_grab.phase == Phase::Figure && index == 0 && surface != s_grab.scene) LeaveScene(device);
	return result;
}

HRESULT STDMETHODCALLTYPE DrawHook(IDirect3DDevice9* device, D3DPRIMITIVETYPE type, UINT start, UINT count)
{
	return Hooked(device, [&] { return s_draw(device, type, start, count); });
}

HRESULT STDMETHODCALLTYPE DrawIndexedHook(IDirect3DDevice9* device, D3DPRIMITIVETYPE type, INT base, UINT lowest, UINT vertices, UINT start,
	UINT count)
{
	return Hooked(device, [&] { return s_drawIndexed(device, type, base, lowest, vertices, start, count); });
}

HRESULT STDMETHODCALLTYPE DrawUpHook(IDirect3DDevice9* device, D3DPRIMITIVETYPE type, UINT count, const void* data, UINT stride)
{
	return Hooked(device, [&] { return s_drawUp(device, type, count, data, stride); });
}

HRESULT STDMETHODCALLTYPE DrawIndexedUpHook(IDirect3DDevice9* device, D3DPRIMITIVETYPE type, UINT lowest, UINT vertices, UINT count,
	const void* indices, D3DFORMAT format, const void* data, UINT stride)
{
	return Hooked(device, [&] { return s_drawIndexedUp(device, type, lowest, vertices, count, indices, format, data, stride); });
}

// Every device shares d3d9.dll's code: hooking the functions the first device's vtable names covers all.
bool Install(IDirect3DDevice9* device)
{
	void** vtable = *reinterpret_cast<void***>(device);
	s_setRenderTarget = reinterpret_cast<SetRenderTargetFn>(vtable[kSetRenderTargetSlot]);
	s_draw = reinterpret_cast<DrawFn>(vtable[kDrawSlot]);
	s_drawIndexed = reinterpret_cast<DrawIndexedFn>(vtable[kDrawIndexedSlot]);
	s_drawUp = reinterpret_cast<DrawUpFn>(vtable[kDrawUpSlot]);
	s_drawIndexedUp = reinterpret_cast<DrawIndexedUpFn>(vtable[kDrawIndexedUpSlot]);
	static game::HookSet hooks; // for the process: the grabs come and go, the hooks stay
	hooks.AttachSystem(reinterpret_cast<void**>(&s_setRenderTarget), reinterpret_cast<void*>(&SetRenderTargetHook), "SetRenderTarget");
	hooks.AttachSystem(reinterpret_cast<void**>(&s_draw), reinterpret_cast<void*>(&DrawHook), "DrawPrimitive");
	hooks.AttachSystem(reinterpret_cast<void**>(&s_drawIndexed), reinterpret_cast<void*>(&DrawIndexedHook), "DrawIndexedPrimitive");
	hooks.AttachSystem(reinterpret_cast<void**>(&s_drawUp), reinterpret_cast<void*>(&DrawUpHook), "DrawPrimitiveUP");
	hooks.AttachSystem(reinterpret_cast<void**>(&s_drawIndexedUp), reinterpret_cast<void*>(&DrawIndexedUpHook), "DrawIndexedPrimitiveUP");
	return static_cast<bool>(hooks.Commit());
}

} // namespace

void Arm(IDirect3DDevice9* device)
{
	static const bool installed = Install(device);
	s_grab = Grab{};
	if (!installed) return Fail("the device's draws could not be hooked");
	D3DCAPS9 caps{};
	device->GetDeviceCaps(&caps);
	s_grab.targetSlots = std::clamp<DWORD>(caps.NumSimultaneousRTs, 1, kMaxTargets);
	s_grab.phase = Phase::Learning;
}

Taken Take()
{
	Grab& g = s_grab;
	if (g.phase == Phase::Learning) {
		if (!g.scene) {
			s_grab = Grab{};
			return std::string("the frame drew nothing depth-tested off the back buffer");
		}
		g.phase = Phase::Backdrop;
		return Waiting{};
	}
	Taken taken = std::string();
	switch (g.phase) {
	case Phase::Done: taken = Grabbed{{std::move(*g.blackRead), std::move(*g.whiteRead), std::move(*g.finished)}, g.counts}; break;
	case Phase::Failed: taken = g.failure; break;
	case Phase::Backdrop: taken = std::string("no figure was drawn on the scene target"); break;
	case Phase::Figure: taken = std::string("the scene target was never left"); break;
	case Phase::Composite: taken = std::string("no composite was drawn on the back buffer"); break;
	case Phase::Off: case Phase::Learning: taken = std::string("no grab was armed"); break;
	}
	s_grab = Grab{}; // Ember's targets let go before the game can reset the device
	return taken;
}

void Cancel()
{
	s_grab = Grab{};
}

void DeviceResetting()
{
	if (s_grab.phase == Phase::Off) return;
	s_grab.black = Target{};
	s_grab.white = Target{};
	s_grab.scene = nullptr;
	if (s_grab.phase != Phase::Failed) Fail("the device was reset during the grab");
}

} // namespace sfxt::preview::twobackdrops
