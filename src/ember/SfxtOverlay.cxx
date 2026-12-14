// Ember's interface over SFxT's Direct3D 9 frames (SfxtOverlay.hxx).
#include "ember/SfxtOverlay.hxx"

#include "ember/ReplayVideo.hxx"
#include "ember/SfxtBackdrop.hxx"
#include "ember/SfxtPictures.hxx"
#include "game/D3D9Hooks.hxx"
#include "game/ModulePlace.hxx"
#include "preview/TwoBackdrops.hxx"
#include "sfxt/Sfxt.hxx"

#include "ui/GameMenu.hxx"
#include "ui/MenuBackdrop.hxx"
#include "ui/OverlayLifecycle.hxx"
#include "ui/SelectionArt.hxx"
#include "ui/SelectionArtD3D9.hxx"
#include "ui/Theme.hxx"
#include "ui/Win32Input.hxx"
#include "ui/Win32InputBridge.hxx"

#include <imgui.h>
#include <imgui_impl_dx9.h>
#include <imgui_impl_win32.h>

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <memory>
#include <string>

namespace sfxte::overlay {

namespace {

OverlayUi s_ui;
std::atomic<HWND> s_window{nullptr};
std::atomic<bool> s_focused{true};
WNDPROC s_gameWndProc;
// What the last frame published, for the window procedure: its menus take the input, and who F10 is for.
std::atomic<bool> s_capture{false};
std::atomic<sf4e::ui::F10Owner> s_f10{sf4e::ui::F10Owner::Game};
// The last frame's interface held the keys and the mouse. Game thread.
bool s_held = false;
sf4e::ui::Win32InputBridge s_inputBridge;
sf4e::ui::OverlayLifecycle s_lifecycle;

// The context's device and Ember's pictures on it. Game thread.
IDirect3DDevice9* s_device;
unsigned s_deviceGeneration;
std::unique_ptr<sf4e::ui::SelectionArt> s_art;

// The interface holds the window's keys now: its menus (as the last frame published) or something it holds them for.
bool HoldsKeys()
{
	return s_capture || (s_ui.holdsKeys && s_ui.holdsKeys());
}

void Released()
{
	if (s_ui.released) s_ui.released();
}

LRESULT CALLBACK OverlayWndProc(HWND window, UINT message, WPARAM w, LPARAM l)
{
	if (message == WM_ACTIVATEAPP && s_focused != (w != 0))
		sfxt::Log("overlay: the game window %s the focus", w ? "has" : "lost");
	if (static bool minimized; message == WM_SIZE && minimized != (w == SIZE_MINIMIZED)) {
		minimized = w == SIZE_MINIMIZED;
		sfxt::Log("overlay: the game window is %s (%ux%u)", minimized ? "minimized" : "back from minimized",
			static_cast<unsigned>(LOWORD(l)), static_cast<unsigned>(HIWORD(l)));
	}
	if (message == WM_ACTIVATEAPP) {
		s_focused = w != 0;
		if (!w) {
			s_inputBridge.RequestClear(); // nothing stays held while away
			Released();
		}
	}
	if (message == WM_CLOSE && s_ui.closing) {
		static bool closed;
		if (!closed) closed = true, s_ui.closing();
	}
	const bool keys = HoldsKeys();
	if (s_ui.takesMessage && s_ui.takesMessage(message, w, l, s_focused && !keys)) return 1;
	{
		const sf4e::ui::OverlayLifecycle::Message handling(s_lifecycle);
		if (ImGui::GetCurrentContext() && s_device) {
			const LRESULT handled = sf4e::ui::HandleOverlayMessage(window, message, w, l, keys, s_f10);
			// Key releases still reach the game, so a key held as the menu opened is not left down there.
			if (handled && message != WM_KEYUP && message != WM_SYSKEYUP) return handled;
		}
	}
	if ((message == WM_KEYDOWN || message == WM_KEYUP) && s_ui.takesKey && s_ui.takesKey(message, static_cast<unsigned>(w)))
		return 0;
	return CallWindowProcW(s_gameWndProc, window, message, w, l);
}

// The context, once: Ember's atlas lives in it for the process's life.
void MakeContext(HWND window)
{
	IMGUI_CHECKVERSION();
	ImGui::CreateContext();
	ImGuiIO& io = ImGui::GetIO();
	io.IniFilename = nullptr; // nothing written next to the game
	io.LogFilename = nullptr;
	ImGui::GetPlatformIO().Platform_SetImeDataFn = nullptr;
	sf4e::ui::SetAtlasBuildLog([](const char* line) { sfxt::Log("overlay: %s", line); });
	ImGui_ImplWin32_Init(window);
	ImGui_ImplWin32_SetInputBridge(&s_inputBridge);
	s_gameWndProc = reinterpret_cast<WNDPROC>(GetWindowLongPtrW(window, GWLP_WNDPROC));
	s_gameWndProc = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&OverlayWndProc)));
}

// The DX9 backend and Ember's pictures on `device`, the old device's let go.
void TakeDevice(IDirect3DDevice9* device)
{
	const sf4e::ui::OverlayLifecycle::Change change(s_lifecycle);
	sf4e::ui::SetMenuArt(nullptr);
	sf4e::menu_backdrop::ArtGone(); // its pictures are the old art's textures
	s_art.reset();
	if (s_device) ImGui_ImplDX9_Shutdown();
	ImGui_ImplDX9_Init(device);
	s_art = std::make_unique<sf4e::ui::SelectionArt>(sf4e::ui::D3D9TextureUploader(device), sfxt::game::GameFolder(),
		sfxt::game::SidecarFolder() + L"\\assets\\selection", [](const std::string& line) { sfxt::Log("art: %s", line.c_str()); });
	sf4e::ui::SetMenuArt(s_art.get());
	// The game's own pictures behind the shell's pages (SfxtBackdrop.hxx), loaded through the art above; once a session.
	sf4e::menu_backdrop::Install(backdrop::Catalog());
	s_device = device;
	++s_deviceGeneration;
}

// The picture's size, which ImGui lays out in (the window's client area may differ), and its scale: Ember covers the same
// share of the picture at every height from 1080 lines up, and never shrinks below its own size.
float FollowBackBuffer(IDirect3DDevice9* device)
{
	IDirect3DSurface9* backBuffer = nullptr;
	D3DSURFACE_DESC desc{};
	if (FAILED(device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &backBuffer)) || !backBuffer) return 1.f;
	backBuffer->GetDesc(&desc);
	backBuffer->Release();
	ImGui_ImplWin32_SetRenderSize(static_cast<float>(desc.Width), static_cast<float>(desc.Height));
	static UINT width, height;
	if (desc.Width != width || desc.Height != height) {
		width = desc.Width;
		height = desc.Height;
		sfxt::Log("overlay: the game draws at %ux%u", width, height);
	}
	return (std::max)(1.f, static_cast<float>(desc.Height) / 1080.f);
}

void RenderDrawData(void*)
{
	ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData());
}

} // namespace

void SetOverlayUi(OverlayUi ui)
{
	s_ui = std::move(ui);
}

void DeviceCreated(IDirect3DDevice9*, HWND window)
{
	s_window = window;
}

void Frame(IDirect3DDevice9* device)
{
	if (!s_ui.draw || !s_window) return;
	if (!ImGui::GetCurrentContext()) MakeContext(s_window);
	if (device != s_device) TakeDevice(device);
	const sf4e::ui::OverlayLifecycle::Frame drawing(s_lifecycle);
	if (!drawing) return;
	const float scale = FollowBackBuffer(device);
	if (sf4e::ui::ApplyTheme(scale, s_ui.interfaceScale ? s_ui.interfaceScale() : 1.f)) ImGui_ImplDX9_InvalidateDeviceObjects();
	ImGui_ImplDX9_NewFrame();
	ImGui_ImplWin32_NewFrame();
	if (s_ui.beginFrame) s_ui.beginFrame();
	ImGui::NewFrame();
	s_art->Pump();
	const OverlayUi::Shown shown = s_ui.draw();
	const bool developer = s_ui.developer && s_ui.developer();
	const bool capture = s_focused && (shown.capture || developer);
	// The game hides the system cursor: while Ember's menus have the mouse, ImGui draws its own into the frame.
	ImGui::GetIO().MouseDrawCursor = capture;
	sf4e::ui::SetOverlayCursorOwnership(capture);
	// What the interface had of the keys and the mouse is let go when it no longer holds them.
	const bool holds = capture || (s_focused && s_ui.holdsKeys && s_ui.holdsKeys());
	if (s_held && !holds) {
		ImGui::GetIO().ClearInputKeys();
		ImGui::GetIO().ClearInputMouse();
	}
	s_held = holds;
	s_capture = capture;
	s_f10 = shown.f10;
	ImGui::Render();
	if (ImGui::GetDrawData()->TotalVtxCount > 0) sfxt::game::DrawOnBackBuffer(device, &RenderDrawData, nullptr);
}

void BeforeReset(IDirect3DDevice9* device)
{
	if (device == s_device) ImGui_ImplDX9_InvalidateDeviceObjects();
	sfxt::preview::twobackdrops::DeviceResetting(); // a costume picture's grab holds render targets of its own
	video::Stop(true); // a video export fails with the device and lets go of its targets before the reset
	Released();
}

void AfterReset(IDirect3DDevice9*, HRESULT result)
{
	if (FAILED(result)) sfxt::Log("overlay: the device's reset failed (0x%08lx); the overlay draws again once it is back",
		static_cast<unsigned long>(result));
}

HWND GameWindow()
{
	return s_window;
}

bool GameWindowFocused()
{
	return s_focused;
}

IDirect3DDevice9* Device()
{
	return s_device;
}

unsigned DeviceGeneration()
{
	return s_deviceGeneration;
}

namespace {

// Where the game's pictures are read: the game's folder, or a lab build's test folder (OverlayUi::artRoot).
std::filesystem::path ArtRoot()
{
	return s_ui.artRoot.empty() ? std::filesystem::path(sfxt::game::GameFolder()) : s_ui.artRoot;
}

} // namespace

PictureStore& Pictures()
{
	// Never destroyed: the process ends in the game's own exit, where neither its device nor the store's reading thread
	// may be waited on.
	static PictureStore* store = new PictureStore(ArtRoot(), [](const std::string& line) { sfxt::Log("%s", line.c_str()); });
	store->BeginFrame(ImGui::GetFrameCount(), s_deviceGeneration, [] { return sf4e::ui::D3D9TextureUploader(s_device); });
	return *store;
}

} // namespace sfxte::overlay
