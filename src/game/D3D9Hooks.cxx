// The game's Direct3D 9 device for the overlay (D3D9Hooks.hxx). Moved from the sidecar (Sidecar.cxx's overlay hooks),
// whose drawing became Ember's overlay host (src/ember/SfxtOverlay).
#include "D3D9Hooks.hxx"
#include "ModulePlace.hxx"

#include <detours/detours.h>

#include <cstdint>
#include <cstdio>

namespace sfxt::game {

namespace {

using Create9Fn = IDirect3D9*(WINAPI*)(UINT);
using CreateDeviceFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3D9*, UINT, D3DDEVTYPE, HWND, DWORD, D3DPRESENT_PARAMETERS*,
	IDirect3DDevice9**);
using PresentFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, const RECT*, const RECT*, HWND, const RGNDATA*);
using ResetFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);
using ChainPresentFn = HRESULT(STDMETHODCALLTYPE*)(IDirect3DSwapChain9*, const RECT*, const RECT*, HWND, const RGNDATA*, DWORD);

// IDirect3D9's CreateDevice, IDirect3DDevice9's Reset and Present, IDirect3DSwapChain9's Present.
constexpr int kCreateDeviceSlot = 16, kResetSlot = 16, kPresentSlot = 17, kChainPresentSlot = 3;

D3D9Frames s_frames;
bool s_presentHook = true;
Create9Fn s_create9;
CreateDeviceFn s_createDevice;
PresentFn s_present;
ResetFn s_reset;
ChainPresentFn s_chainPresent;
IDirect3DDevice9* s_device;  // the game's newest device, a reference held: the frame end presents through it
void* s_presentEntry;        // d3d9's Present as found, before the detour: its first bytes say who hooks it now
unsigned s_presents;         // the device's Present calls through the hook
HWND s_window;               // the game's window: the focus window the overlay draws in, or the device window
unsigned s_resets;           // Reset calls on the game's devices, for the still-lost line

template <class... Args> void Note(const char* format, Args... args)
{
	if (!s_frames.note) return;
	char line[384];
	std::snprintf(line, sizeof line, format, args...);
	s_frames.note(line);
}

void Present(IDirect3DDevice9* device)
{
	if (s_frames.present) s_frames.present(device);
}

// A step's hooks committed together: the device's functions are found only once the game has one. Each step runs once
// and keeps its hooks for the process.
void Commit(HookSet& hooks, const char* step)
{
	if (const HookResult result = hooks.Commit(); !result) Note("overlay: hooking %s FAILED (%s)", step, Describe(result).c_str());
}

// While Present keeps failing: one line every 5 s with the state that tells a device that stays lost while the game
// keeps running (H2 of notes/sfxt/field/triage-blackscreen-2026-12-06.md) from a game thread that stopped writing (H3):
// the cooperative level, the game window's state, and how many Resets the game made since the last line.
void NoteStillLost(HRESULT result)
{
	static ULONGLONG lastLine;  // 0: nothing has failed since Present last worked
	static unsigned resetsAtLine;
	if (result == D3D_OK) {
		lastLine = 0;
		return;
	}
	const ULONGLONG now = GetTickCount64();
	if (lastLine && now - lastLine < 5000) return;
	const HRESULT cooperative = s_device ? s_device->TestCooperativeLevel() : E_FAIL;
	const bool iconic = s_window && IsIconic(s_window) != 0;
	const bool foreground = s_window && GetForegroundWindow() == s_window;
	const bool topmost = s_window && (GetWindowLongPtrW(s_window, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
	Note("overlay: still lost: Present 0x%08lx, TestCooperativeLevel 0x%08lx, iconic %d, foreground %d, topmost %d, "
		"%u resets since the last line", static_cast<unsigned long>(result), static_cast<unsigned long>(cooperative),
		iconic ? 1 : 0, foreground ? 1 : 0, topmost ? 1 : 0, s_resets - resetsAtLine);
	lastLine = now;
	resetsAtLine = s_resets;
}

// A Present's result when it differs from the last one's: a lost device and its return, for a black screen's log.
HRESULT Presented(HRESULT result)
{
	static HRESULT last = D3D_OK;
	if (result != last) {
		last = result;
		const char* what = result == D3D_OK               ? "the frames show again"
			: result == D3DERR_DEVICELOST                ? "the device is lost: the game must reset it"
			: result == D3DERR_DEVICEREMOVED             ? "the device is gone"
			: result == D3DERR_DRIVERINTERNALERROR       ? "the driver failed"
			                                             : "not shown";
		Note("overlay: Present returned 0x%08lx: %s", static_cast<unsigned long>(result), what);
	}
	NoteStillLost(result);
	return result;
}

HRESULT STDMETHODCALLTYPE PresentHook(IDirect3DDevice9* device, const RECT* src, const RECT* dst, HWND window, const RGNDATA* dirty)
{
	++s_presents;
	Present(device);
	return Presented(s_present(device, src, dst, window, dirty));
}

// A frame shown through the swap chain's own Present never passes the device's: the overlay draws here instead, only
// while the device's Present stays uncalled between two of these.
HRESULT STDMETHODCALLTYPE ChainPresentHook(IDirect3DSwapChain9* chain, const RECT* src, const RECT* dst, HWND window,
	const RGNDATA* dirty, DWORD flags)
{
	static unsigned seen;
	if (seen == s_presents) {
		static bool logged;
		if (!logged) logged = true, Note("overlay: the game presents its swap chain itself; drawing there");
		if (IDirect3DDevice9* device; SUCCEEDED(chain->GetDevice(&device))) {
			Present(device);
			device->Release();
		}
	}
	seen = s_presents;
	return Presented(s_chainPresent(chain, src, dst, window, dirty, flags));
}

HRESULT STDMETHODCALLTYPE ResetHook(IDirect3DDevice9* device, D3DPRESENT_PARAMETERS* params)
{
	if (s_frames.beforeReset) s_frames.beforeReset(device);
	if (params && s_frames.presentParameters) s_frames.presentParameters(params);
	const HRESULT result = s_reset(device, params);
	++s_resets;
	if (params)
		Note("overlay: device reset to %ux%u %s: 0x%08lx", params->BackBufferWidth, params->BackBufferHeight,
			params->Windowed ? "windowed" : "full screen", static_cast<unsigned long>(result));
	if (s_frames.afterReset) s_frames.afterReset(device, result);
	return result;
}

// Every device shares d3d9.dll's code, so hooking the first one's vtable covers all.
void HookDevice(IDirect3DDevice9* device)
{
	void** vtable = *reinterpret_cast<void***>(device);
	s_presentEntry = vtable[kPresentSlot];
	s_present = reinterpret_cast<PresentFn>(vtable[kPresentSlot]);
	s_reset = reinterpret_cast<ResetFn>(vtable[kResetSlot]);
	static HookSet hooks;
	if (s_presentHook) hooks.AttachSystem(reinterpret_cast<void**>(&s_present), reinterpret_cast<void*>(&PresentHook), "Present");
	hooks.AttachSystem(reinterpret_cast<void**>(&s_reset), reinterpret_cast<void*>(&ResetHook), "Reset");
	if (IDirect3DSwapChain9* chain; SUCCEEDED(device->GetSwapChain(0, &chain))) {
		s_chainPresent = reinterpret_cast<ChainPresentFn>((*reinterpret_cast<void***>(chain))[kChainPresentSlot]);
		hooks.AttachSystem(reinterpret_cast<void**>(&s_chainPresent), reinterpret_cast<void*>(&ChainPresentHook), "SwapChain::Present");
		chain->Release();
	}
	Commit(hooks, "the device");
}

HRESULT STDMETHODCALLTYPE CreateDeviceHook(IDirect3D9* d3d, UINT adapter, D3DDEVTYPE type, HWND window, DWORD flags,
	D3DPRESENT_PARAMETERS* params, IDirect3DDevice9** device)
{
	if (params && s_frames.presentParameters) s_frames.presentParameters(params);
	const HRESULT result = s_createDevice(d3d, adapter, type, window, flags, params, device);
	if (FAILED(result)) return result;
	if (s_device) s_device->Release();
	(s_device = *device)->AddRef();
	if (!s_present) {
		HookDevice(*device);
		char d3d9[MAX_PATH] = "?";
		GetModuleFileNameA(GetModuleHandleA("d3d9.dll"), d3d9, MAX_PATH);
		Note("overlay: device %ux%u %s, multisample %d, swap effect %d, d3d9 %s", params->BackBufferWidth,
			params->BackBufferHeight, params->Windowed ? "windowed" : "full screen", static_cast<int>(params->MultiSampleType),
			static_cast<int>(params->SwapEffect), d3d9);
	}
	// The focus window takes the input; a device made without one draws on its device window.
	s_window = window ? window : params ? params->hDeviceWindow : nullptr;
	if (s_frames.created) s_frames.created(*device, s_window);
	return result;
}

IDirect3D9* WINAPI Create9Hook(UINT version)
{
	IDirect3D9* d3d = s_create9(version);
	if (d3d && !s_createDevice) {
		s_createDevice = reinterpret_cast<CreateDeviceFn>((*reinterpret_cast<void***>(d3d))[kCreateDeviceSlot]);
		static HookSet hooks;
		hooks.AttachSystem(reinterpret_cast<void**>(&s_createDevice), reinterpret_cast<void*>(&CreateDeviceHook), "CreateDevice");
		Commit(hooks, "CreateDevice");
	}
	return d3d;
}

} // namespace

void AttachD3D9(HookSet& hooks, const D3D9Frames& frames, bool presentHook)
{
	s_frames = frames;
	s_presentHook = presentHook;
	s_create9 = reinterpret_cast<Create9Fn>(DetourFindFunction("d3d9.dll", "Direct3DCreate9"));
	hooks.AttachSystem(reinterpret_cast<void**>(&s_create9), reinterpret_cast<void*>(&Create9Hook), "Direct3DCreate9");
}

void FrameEnded()
{
	static unsigned presented, since;
	since = s_presents == presented ? since + 1 : 0;
	presented = s_presents;
	if (since < 2 || !s_device || s_device->TestCooperativeLevel() != D3D_OK) return;
	static bool told;
	if (!told) {
		told = true;
		char target[MAX_PATH + 16] = "no jump";
		const BYTE* entry = static_cast<const BYTE*>(s_presentEntry);
		if (entry[0] == 0xE9) Where(reinterpret_cast<std::uintptr_t>(entry + 5) + *reinterpret_cast<const std::int32_t*>(entry + 1), target, sizeof target);
		Note("overlay: Present no longer passes our hook (%u did): its entry is %02x %02x %02x %02x %02x (%s); the overlay "
			"draws at the frame's end", s_presents, entry[0], entry[1], entry[2], entry[3], entry[4], target);
	}
	Present(s_device);
}

bool DrawOnBackBuffer(IDirect3DDevice9* device, void (*draw)(void* context), void* context)
{
	// The game's state is kept first: a render target switch resets the viewport, which the block must hold as the game
	// had it. Without a block nothing is changed, as nothing could be put back.
	IDirect3DStateBlock9* kept = nullptr;
	if (const HRESULT hr = device->CreateStateBlock(D3DSBT_ALL, &kept); FAILED(hr)) {
		static bool told;
		if (!told) told = true, Note("overlay: CreateStateBlock failed (0x%08lx): nothing of the overlay is drawn", hr);
		return false;
	}
	IDirect3DSurface9* backBuffer = nullptr;
	if (const HRESULT hr = device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &backBuffer); FAILED(hr)) {
		static bool told;
		if (!told) told = true, Note("overlay: GetBackBuffer failed (0x%08lx): nothing of the overlay is drawn", hr);
		kept->Release();
		return false;
	}
	IDirect3DSurface9 *target = nullptr, *depth = nullptr;
	device->GetRenderTarget(0, &target);
	const bool retarget = target && target != backBuffer;
	if (retarget) {
		static bool logged;
		if (!logged) logged = true, Note("overlay: the game presents with another render target bound; drawing on the back buffer");
		device->GetDepthStencilSurface(&depth); // the game's may be smaller than the back buffer; the overlay needs none
		device->SetDepthStencilSurface(nullptr);
		device->SetRenderTarget(0, backBuffer);
	}
	device->SetRenderState(D3DRS_COLORWRITEENABLE, 0xF);
	device->SetRenderState(D3DRS_CLIPPLANEENABLE, 0);
	device->SetRenderState(D3DRS_VERTEXBLEND, D3DVBF_DISABLE);
	device->SetRenderState(D3DRS_INDEXEDVERTEXBLENDENABLE, FALSE);
	device->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
	device->SetTextureStageState(0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
	device->SetTextureStageState(0, D3DTSS_TEXCOORDINDEX, 0);
	device->SetSamplerState(0, D3DSAMP_MAXMIPLEVEL, 0);
	device->SetSamplerState(0, D3DSAMP_SRGBTEXTURE, FALSE);
	device->SetStreamSourceFreq(0, 1);
	const HRESULT began = device->BeginScene();
	if (SUCCEEDED(began)) {
		draw(context);
		device->EndScene();
	} else {
		static bool told;
		if (!told) told = true, Note("overlay: BeginScene failed (0x%08lx): nothing of the overlay is drawn", began);
	}
	// The game's targets first, then its state: setting a target resets the viewport, which the block then puts back.
	if (retarget) {
		device->SetRenderTarget(0, target);
		device->SetDepthStencilSurface(depth);
	}
	kept->Apply();
	kept->Release();
	if (depth) depth->Release();
	if (target) target->Release();
	backBuffer->Release();
	return SUCCEEDED(began);
}

} // namespace sfxt::game
