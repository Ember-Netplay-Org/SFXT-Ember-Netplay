// The launcher's window (SfxtLauncherWindow.hxx): a Direct3D 9 window with Dear ImGui, as the library's launch window
// (ui/RecoverySurface) has it, drawing the library's GameMenu in SFxT Ember's theme, with pads through the library's
// RecoveryController. The pages are this file's; the folder check and every decision after an answer are the launcher's.
#include "ember/SfxtLauncherWindow.hxx"

#include "Version.hxx"
#include "common/Localization.hxx"
#include "common/PadKind.hxx"
#include "common/ProductIdentity.hxx"
#include "platform/Utf8.hxx"
#include "ui/GameMenu.hxx"
#include "ui/MenuRows.hxx"
#include "ui/RecoveryController.hxx"
#include "ui/Theme.hxx"
#include "ui/V2.hxx"
#include "ui/VersionLine.hxx"

#include <windows.h>
#include <d3d9.h>
#include <shobjidl.h>
#include <wincodec.h>

#include <imgui.h>
#include <imgui_impl_dx9.h>
#include <imgui_impl_win32.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace sfxte::launcherwindow {
namespace {

namespace ui = sf4e::ui;
namespace gc = sfxt::gamecheck;
using sf4e::platform::WideToUtf8;

// The window's size at 96 dpi, the library's launch window's.
constexpr int kWidth = 940, kHeight = 720;

// Set by the window procedure, read by the frame loop (RecoverySurface's rules): devices came or went; the window lost
// the focus or was minimized, so the pads are disarmed until released.
bool g_devicesChanged = false, g_deactivated = false;

LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM w, LPARAM l) {
	if (message == WM_DEVICECHANGE) g_devicesChanged = true;
	if ((message == WM_ACTIVATE && LOWORD(w) == WA_INACTIVE) || (message == WM_ACTIVATEAPP && !w) || (message == WM_SIZE && w == SIZE_MINIMIZED))
		g_deactivated = true;
	if (ImGui::GetCurrentContext())
		if (const LRESULT handled = ImGui_ImplWin32_WndProcHandler(window, message, w, l)) return handled;
	// Never narrower than the layout with the pane beside the cards (the focused card's words whole on the left), unless the
	// display itself is narrower.
	if (message == WM_GETMINMAXINFO) {
		MONITORINFO monitor{};
		monitor.cbSize = sizeof monitor;
		const UINT dpi = GetDpiForWindow(window);
		if (dpi && GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor)) {
			auto* size = reinterpret_cast<MINMAXINFO*>(l);
			size->ptMinTrackSize.x = (std::min)(MulDiv(kWidth, dpi, 96), int(monitor.rcWork.right - monitor.rcWork.left) * 9 / 10);
			size->ptMinTrackSize.y = (std::min)(MulDiv(kHeight * 3 / 4, dpi, 96), int(monitor.rcWork.bottom - monitor.rcWork.top) * 9 / 10);
			return 0;
		}
	}
	if (message == WM_CLOSE) {
		PostQuitMessage(0);
		return 0;
	}
	return DefWindowProcW(window, message, w, l);
}

// The window, its device and the Dear ImGui context: one Window's pages before a start, or one RenderPage. Shown, it is sized for
// its display's dpi and centred in the work area; off screen (the render switch) its picture is 940 x 720 at scale 1.
class Host {
public:
	explicit Host(bool shown, int width = kWidth, int height = kHeight) : shown_(shown) {
		com_ = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE));
		WNDCLASSW wc{};
		wc.lpfnWndProc = WindowProc;
		wc.hInstance = GetModuleHandleW(nullptr);
		wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
		wc.hIcon = LoadIconW(wc.hInstance, MAKEINTRESOURCEW(1)); // Launcher.rc's mark
		const std::wstring windowClass = ember::WindowClassName(L"Launcher");
		wc.lpszClassName = windowClass.c_str();
		RegisterClassW(&wc);
		RECT frame{0, 0, width, height};
		AdjustWindowRect(&frame, WS_OVERLAPPEDWINDOW, FALSE);
		window_ = CreateWindowW(wc.lpszClassName, sf4e::platform::Utf8ToWide(ember::Product().branding.productName).c_str(), WS_OVERLAPPEDWINDOW,
		                        CW_USEDEFAULT, CW_USEDEFAULT, frame.right - frame.left, frame.bottom - frame.top, nullptr, nullptr, wc.hInstance, nullptr);
		if (!window_) return;
		if (shown_) FitToDisplay();
		d3d_ = Direct3DCreate9(D3D_SDK_VERSION);
		RECT client{};
		GetClientRect(window_, &client);
		params_.Windowed = TRUE;
		params_.SwapEffect = D3DSWAPEFFECT_DISCARD;
		params_.hDeviceWindow = window_;
		params_.PresentationInterval = D3DPRESENT_INTERVAL_ONE;
		params_.BackBufferFormat = D3DFMT_X8R8G8B8;
		params_.BackBufferWidth = static_cast<UINT>(client.right);
		params_.BackBufferHeight = static_cast<UINT>(client.bottom);
		if (!d3d_ || FAILED(d3d_->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, window_, D3DCREATE_SOFTWARE_VERTEXPROCESSING, &params_, &device_))) {
			device_ = nullptr;
			return;
		}
		ImGui::CreateContext();
		ImGuiIO& io = ImGui::GetIO();
		io.IniFilename = nullptr;
		// Pads reach the menu through RecoveryController only (the backend is built without gamepad support).
		io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
		ui::ApplyTheme(Scale());
		ImGui_ImplWin32_Init(window_);
		ImGui_ImplDX9_Init(device_);
		if (shown_) {
			pads_ = std::make_unique<ui::RecoveryController>(window_);
			ShowWindow(window_, SW_SHOW);
			UpdateWindow(window_);
		}
	}
	~Host() {
		pads_.reset(); // before the window it is bound to
		if (device_) {
			ImGui_ImplDX9_Shutdown();
			ImGui_ImplWin32_Shutdown();
			ImGui::DestroyContext();
			device_->Release();
		}
		if (d3d_) d3d_->Release();
		if (window_) DestroyWindow(window_);
		if (com_) CoUninitialize();
	}
	Host(const Host&) = delete;
	Host& operator=(const Host&) = delete;

	bool Ready() const { return device_ != nullptr; }
	HWND Window() const { return window_; }

	enum class Step { Draw, Wait, Closed };
	// The window's messages, then a frame begun when one can be drawn now (Draw), none while the window is minimized or
	// its device is lost (Wait), or none ever again (Closed).
	Step Begin() {
		MSG message;
		bool quit = false;
		while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
			quit |= message.message == WM_QUIT;
			TranslateMessage(&message);
			DispatchMessageW(&message);
		}
		if (pads_ && std::exchange(g_deactivated, false)) pads_->Deactivate();
		if (quit) return Step::Closed;
		RECT client{};
		GetClientRect(window_, &client);
		const HRESULT state = device_->TestCooperativeLevel();
		if (IsIconic(window_) || !client.right || !client.bottom || state == D3DERR_DEVICELOST) return Wait();
		if (state == D3DERR_DEVICENOTRESET || params_.BackBufferWidth != UINT(client.right) || params_.BackBufferHeight != UINT(client.bottom)) {
			ImGui_ImplDX9_InvalidateDeviceObjects();
			params_.BackBufferWidth = client.right;
			params_.BackBufferHeight = client.bottom;
			if (FAILED(device_->Reset(&params_))) return Wait();
		}
		if (ui::ApplyTheme(Scale())) ImGui_ImplDX9_InvalidateDeviceObjects();
		ImGui_ImplDX9_NewFrame();
		ImGui_ImplWin32_NewFrame();
		ImGui::NewFrame();
		ReadInput();
		return Step::Draw;
	}
	// The frame drawn into the back buffer; `capture` gets it before it is presented (the back buffer is discarded then).
	bool End(const std::wstring& capture = {}) {
		ImGui::Render();
		device_->Clear(0, nullptr, D3DCLEAR_TARGET, D3DCOLOR_XRGB(20, 19, 18), 1, 0);
		if (SUCCEEDED(device_->BeginScene())) {
			ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData());
			device_->EndScene();
		}
		const bool saved = capture.empty() || SavePng(capture);
		device_->Present(nullptr, nullptr, nullptr, nullptr);
		return saved;
	}
	// A native box over the window (the folder picker): the pads are disarmed first, so a button held through it cannot
	// press when it closes.
	void BeforeModal() {
		if (pads_) pads_->Deactivate();
	}

private:
	float Scale() const { return shown_ ? ImGui_ImplWin32_GetDpiScaleForHwnd(window_) : 1.f; }
	Step Wait() {
		MsgWaitForMultipleObjects(0, nullptr, FALSE, 50, QS_ALLINPUT);
		return Step::Wait;
	}
	void FitToDisplay() {
		const UINT dpi = GetDpiForWindow(window_);
		MONITORINFO monitor{};
		monitor.cbSize = sizeof monitor;
		if (!dpi || !GetMonitorInfoW(MonitorFromWindow(window_, MONITOR_DEFAULTTONEAREST), &monitor)) return;
		const int workWidth = monitor.rcWork.right - monitor.rcWork.left, workHeight = monitor.rcWork.bottom - monitor.rcWork.top;
		const int width = (std::min)(MulDiv(kWidth, dpi, 96), workWidth * 9 / 10), height = (std::min)(MulDiv(kHeight, dpi, 96), workHeight * 9 / 10);
		SetWindowPos(window_, nullptr, monitor.rcWork.left + (workWidth - width) / 2, monitor.rcWork.top + (workHeight - height) / 2, width, height,
		             SWP_NOZORDER | SWP_NOACTIVATE);
	}
	// The menu's input: the keys and, while the window is in front, the pads; off screen, none.
	void ReadInput() {
		ui::MenuInput input;
		if (pads_) {
			if (std::exchange(g_devicesChanged, false)) pads_->DevicesChanged();
			input.held = pads_->Poll(ui::KeyboardMenuBits(), GetForegroundWindow() == window_);
		}
		ui::SetMenuInput(input);
		switch (pads_ ? pads_->Family() : ui::PadFamily::Keyboard) {
		case ui::PadFamily::Xbox: ui::SetMenuGlyphs(sf4e::input::PadXInput, sf4e::input::xinput::A, sf4e::input::xinput::B); break;
		case ui::PadFamily::DirectInput: ui::SetMenuGlyphs(sf4e::input::PadDirectInput, 0, 0, "1", "2"); break;
		default: ui::SetMenuGlyphs(sf4e::input::PadKeyboard, 0, 0); break;
		}
	}
	// The back buffer as a PNG, through WIC.
	bool SavePng(const std::wstring& path) {
		IDirect3DSurface9 *target = nullptr, *copy = nullptr;
		IWICImagingFactory* factory = nullptr;
		IWICStream* stream = nullptr;
		IWICBitmapEncoder* encoder = nullptr;
		IWICBitmapFrameEncode* frame = nullptr;
		D3DSURFACE_DESC desc{};
		D3DLOCKED_RECT bits{};
		bool saved = SUCCEEDED(device_->GetRenderTarget(0, &target)) && SUCCEEDED(target->GetDesc(&desc)) &&
		             SUCCEEDED(device_->CreateOffscreenPlainSurface(desc.Width, desc.Height, desc.Format, D3DPOOL_SYSTEMMEM, &copy, nullptr)) &&
		             SUCCEEDED(device_->GetRenderTargetData(target, copy)) && SUCCEEDED(copy->LockRect(&bits, nullptr, 0));
		if (saved) {
			// The back buffer's fourth byte is undefined (X8R8G8B8); Windows' PNG encoder takes BGRA, not BGRX, so it is made opaque.
			for (UINT y = 0; y < desc.Height; ++y)
				for (UINT x = 0; x < desc.Width; ++x) static_cast<BYTE*>(bits.pBits)[y * bits.Pitch + x * 4 + 3] = 0xFF;
			WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
			saved = SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) &&
			        SUCCEEDED(factory->CreateStream(&stream)) && SUCCEEDED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) &&
			        SUCCEEDED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) &&
			        SUCCEEDED(encoder->Initialize(stream, WICBitmapEncoderNoCache)) && SUCCEEDED(encoder->CreateNewFrame(&frame, nullptr)) &&
			        SUCCEEDED(frame->Initialize(nullptr)) && SUCCEEDED(frame->SetSize(desc.Width, desc.Height)) &&
			        SUCCEEDED(frame->SetPixelFormat(&format)) && format == GUID_WICPixelFormat32bppBGRA &&
			        SUCCEEDED(frame->WritePixels(desc.Height, UINT(bits.Pitch), UINT(bits.Pitch) * desc.Height, static_cast<BYTE*>(bits.pBits))) &&
			        SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit());
			copy->UnlockRect();
		}
		for (IUnknown* held : std::initializer_list<IUnknown*>{frame, encoder, stream, factory, copy, target})
			if (held) held->Release();
		return saved;
	}

	bool shown_, com_ = false;
	HWND window_ = nullptr;
	IDirect3D9* d3d_ = nullptr;
	IDirect3DDevice9* device_ = nullptr;
	D3DPRESENT_PARAMETERS params_{};
	std::unique_ptr<ui::RecoveryController> pads_;
};

// The folder box, opening at `folder` when it is there. True with the folder picked.
bool PickFolder(HWND owner, std::wstring& folder) {
	IFileOpenDialog* box = nullptr;
	if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&box)))) return false;
	DWORD options = 0;
	box->GetOptions(&options);
	box->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
	box->SetTitle(L"Choose the Street Fighter X Tekken folder (the one with SFTK.exe)");
	IShellItem* at = nullptr;
	if (!folder.empty() && SUCCEEDED(SHCreateItemFromParsingName(folder.c_str(), nullptr, IID_PPV_ARGS(&at)))) {
		box->SetFolder(at);
		at->Release();
	}
	IShellItem* item = nullptr;
	PWSTR path = nullptr;
	const bool picked = SUCCEEDED(box->Show(owner)) && SUCCEEDED(box->GetResult(&item)) && SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path));
	if (picked) folder = path;
	CoTaskMemFree(path);
	if (item) item->Release();
	box->Release();
	return picked;
}

ui::Tone ToneOf(gc::GameCheck check) {
	switch (gc::Of(check).mood) {
	case gc::Mood::Good: return ui::Tone::Success;
	case gc::Mood::Note: return ui::Tone::Pending;
	case gc::Mood::Question: return ui::Tone::Neutral;
	case gc::Mood::Problem: break;
	}
	return ui::Tone::Error;
}

// What a press on a page asks for.
enum class Choice { Browse, Continue, Start, ChooseAnother, Back, Copy, StartFresh, Close };

// A card and what pressing it asks for.
struct PageRow {
	ui::MenuEntry entry;
	Choice choice;
};

// One page as it is drawn: its title, its one line in its tone, the folder it is about (none where a card shows it), its
// cards, the one to press first marked, and what Back does (none: the page has nothing to go back to).
struct PageView {
	std::string title, line;
	ui::Tone tone = ui::Tone::Neutral;
	std::optional<std::wstring> folder;
	std::vector<PageRow> rows;
	std::optional<Choice> back;
};

PageRow Primary(PageRow row) {
	row.entry.valueHighlighted = row.entry.enabled;
	return row;
}

PageRow CloseRow() { return {ui::Row("close", sf4e::loc::T("common.close"), "Closes SFxT Ember without starting the game."), Choice::Close}; }

// The folder page: the Game folder card (the path; Select browses), Continue for a folder the game can start from, Close.
PageView FolderPage(const std::wstring& folder, const Finding& check, std::optional<Choice> back) {
	const bool playable = gc::Playable(check.check);
	ui::MenuEntry browse = ui::Value("browse", "Game folder", folder.empty() ? "Not chosen" : WideToUtf8(folder),
	                                 "Opens a folder box. Choose the folder that holds SFTK.exe, the game you play. SFxT Ember reads the "
	                                 "game from it and never changes its files.");
	browse.adjustable = false;
	browse.hint = "Browse";
	browse.valueHighlighted = !playable;
	return {gc::Of(gc::GameCheck::NoFolder).title, gc::Line(check), ToneOf(check.check), std::nullopt,
	        {{browse, Choice::Browse},
	         Primary({ui::Row("continue", "Continue",
	                          playable ? "Starts the game from this folder. SFxT Ember remembers it for the next starts."
	                                   : "Choose a folder the game can start from first.",
	                          playable),
	                  Choice::Continue}),
	         CloseRow()},
	        back};
}

// The problem page: what stopped the start, about its folder; Try again (or Start offline) where a second try can help,
// Choose another folder, Close.
PageView ProblemPage(const std::wstring& folder, const Finding& problem) {
	const gc::Result& result = gc::Of(problem.check);
	PageView page{result.title, gc::Line(problem), ToneOf(problem.check), folder, {}, Choice::Close};
	if (*result.startLabel) page.rows.push_back(Primary({ui::Row("start", result.startLabel, "Starts the game from the same folder."), Choice::Start}));
	page.rows.push_back({ui::Row("choose", "Choose another folder", "Opens the game folder page, to choose the folder of the game you play."),
	                     Choice::ChooseAnother});
	page.rows.push_back(CloseRow());
	return page;
}

// The save page: the question, or why the copy just failed; Copy my save, Start fresh, Close.
PageView SavePage(const SaveQuestion& question) {
	const std::string ask = "SFxT Ember keeps its own save. Copy your Street Fighter X Tekken save from " + question.savedOn +
	                        " into it? Your original stays where it is.";
	return {"Your Street Fighter X Tekken save",
	        question.failure.empty() ? ask : "Your save could not be copied (" + question.failure + "). Nothing was changed: try again, or start fresh.",
	        question.failure.empty() ? ui::Tone::Neutral : ui::Tone::Error,
	        std::nullopt,
	        {Primary({ui::Row("copy", "Copy my save",
	                          "Copies your save, with the game's config.ini and input.ini, into SFxT Ember's own folder. Your original "
	                          "stays where it is, and the game played without SFxT Ember keeps using it."),
	                  Choice::Copy}),
	         {ui::Row("fresh", "Start fresh", "SFxT Ember starts with a new save of its own. Your save stays where it is; this is not asked again."),
	          Choice::StartFresh},
	         CloseRow()},
	        Choice::Close};
}

// The pane left of the cards: the page's line, the folder in a box, and the focused card's words whole in a box, as the
// library's launch window draws them (ui/RecoveryMenu DrawRecoveryPane).
void DrawPane(const PageView& page, const ui::MenuEntry* row) {
	const float s = ui::Scale();
	const auto& c = ui::v2::Colors();
	ui::v2::Paragraph(page.line, 18 * s, page.tone == ui::Tone::Neutral ? c.text : ImGui::ColorConvertFloat4ToU32(ui::ToneColor(page.tone)));
	const auto box = [&](const char* id, const std::string& heading, const std::string& words) {
		ImGui::Dummy(ImVec2(0, 8 * s));
		ImGui::PushStyleColor(ImGuiCol_ChildBg, ImGui::ColorConvertU32ToFloat4(c.frame));
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(16 * s, 12 * s));
		ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 4 * s);
		ImGui::BeginChild(id, ImVec2(-1, 0), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_Borders,
		                  ImGuiWindowFlags_NoNavInputs);
		ui::v2::Paragraph(heading, 15 * s, c.muted);
		ui::v2::Paragraph(words, 16 * s, c.text);
		ImGui::EndChild();
		ImGui::PopStyleVar(2);
		ImGui::PopStyleColor();
	};
	if (page.folder) box("launcher-folder", "Game folder", page.folder->empty() ? "None chosen yet" : WideToUtf8(*page.folder));
	if (row && !row->detail.empty()) box("launcher-row", row->label, row->detail);
}

// One frame of a page, on the whole window: what was pressed, if anything.
std::optional<Choice> DrawPage(ui::GameMenu& menu, const PageView& page) {
	const ImGuiViewport* vp = ImGui::GetMainViewport();
	ImGui::SetNextWindowPos(vp->Pos);
	ImGui::SetNextWindowSize(vp->Size);
	ImGui::Begin("SFxT Ember###EmberLauncher", nullptr,
	             ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollWithMouse |
	                 ImGuiWindowFlags_NoNavInputs);
	const float s = ui::Scale(), width = vp->Size.x;
	// Too narrow for the pane beside the cards, the line goes to the hint bar (the library's launch window's rule).
	const bool column = !ui::v2::Narrow(width, s) && width - 2 * ui::v2::SideMargin(width, s) >= 820 * s;
	menu.paneLeft = menu.customDetail = true;
	menu.backdrop = false;
	menu.listWidth = 520.f;
	menu.footerNote = ui::VersionLine(SFXT_EMBER_VERSION);
	menu.backInert = !page.back;
	menu.backHint = page.back == Choice::Close ? sf4e::loc::T("common.close") : sf4e::loc::T("common.back");
	std::vector<ui::MenuEntry> entries;
	for (const PageRow& row : page.rows) entries.push_back(row.entry);
	const ui::MenuAction action = menu.Draw(page.title.c_str(), entries, column ? "" : page.line.c_str(), [&](const std::string& id) {
		const auto row = std::find_if(entries.begin(), entries.end(), [&](const ui::MenuEntry& e) { return e.id == id; });
		DrawPane(page, row == entries.end() ? nullptr : &*row);
	}, 1, {}, {}, false, 100, page.tone);
	ImGui::End();
	if (action.kind == ui::MenuAction::Close) return page.back;
	if (action.kind != ui::MenuAction::Activate) return std::nullopt;
	const auto pressed = std::find_if(page.rows.begin(), page.rows.end(), [&](const PageRow& r) { return r.entry.id == action.id; });
	return pressed == page.rows.end() ? std::nullopt : std::optional<Choice>(pressed->choice);
}

// The folder and problem pages of one question: the problem page turns into the folder page on Choose another folder (Back
// returns to it), and the folder page checks each folder picked.
class GamePages {
public:
	GamePages(const Question& question, CheckFolder check) : check_(std::move(check)), folder_(question.folder), firstStart_(question.firstStart) {
		if (question.finding.check == gc::GameCheck::NoFolder) OpenFolder(std::nullopt);
		else ShowProblem(question.finding);
	}

	PageView View() const {
		if (problem_ && !folderOpen_) return ProblemPage(folder_, *problem_);
		// Back: to the problem page it came from; Close when the player asked to change the folder; none on the first start.
		const std::optional<Choice> back = problem_ ? std::optional<Choice>(Choice::Back) : firstStart_ ? std::nullopt : std::optional<Choice>(Choice::Close);
		return FolderPage(folder_, folderCheck_, back);
	}
	ui::GameMenu& Menu() { return menu_; }
	const std::wstring& Folder() const { return folder_; }

	// A press that stays inside the pages; false for one that answers the question.
	bool Handle(Choice choice, Host& host) {
		switch (choice) {
		case Choice::Browse:
			host.BeforeModal();
			if (std::wstring picked = folder_; PickFolder(host.Window(), picked)) {
				folder_ = std::move(picked);
				OpenFolder(problem_);
			}
			return true;
		case Choice::ChooseAnother: OpenFolder(problem_); return true;
		case Choice::Back: ShowProblem(*problem_); return true;
		default: return false;
		}
	}

private:
	void OpenFolder(std::optional<Finding> from) {
		problem_ = std::move(from);
		folderOpen_ = true;
		folderCheck_ = folder_.empty() ? Finding{} : check_(folder_);
		Refocus();
	}
	void ShowProblem(Finding problem) {
		problem_ = std::move(problem);
		folderOpen_ = false;
		Refocus();
	}
	// A page starts with the highlight on what it is for: its marked card.
	void Refocus() {
		menu_.navigation = ui::MenuNavigation("launcher");
		const PageView view = View();
		const auto first = std::find_if(view.rows.begin(), view.rows.end(), [](const PageRow& r) { return r.entry.valueHighlighted; });
		if (first != view.rows.end()) menu_.navigation.Prefer(first->entry.id);
	}

	CheckFolder check_;
	std::wstring folder_;
	bool firstStart_;
	std::optional<Finding> problem_; // the start's problem the pages are about, if any
	bool folderOpen_ = false;
	Finding folderCheck_;
	ui::GameMenu menu_;
};

} // namespace

struct Window::Surface {
	Host host{true};
};

Window::Window() = default;
Window::~Window() = default;

bool Window::Open() {
	if (!surface_) surface_ = std::make_unique<Surface>();
	if (surface_->host.Ready()) return true;
	MessageBoxW(nullptr, sf4e::platform::Utf8ToWide(sf4e::loc::T("recovery.d3d_failed")).c_str(), L"SFxT Ember", MB_ICONERROR | MB_OK);
	surface_.reset();
	return false;
}

void Window::Close() { surface_.reset(); }

// The window's frames until `decide` answers a press; nullopt when the window was closed.
template <class Draw, class Decide> auto RunPages(Host& host, Draw draw, Decide decide) -> decltype(decide(Choice::Close)) {
	for (;;) {
		const Host::Step step = host.Begin();
		if (step == Host::Step::Closed) return decide(Choice::Close);
		if (step == Host::Step::Wait) continue;
		const std::optional<Choice> choice = draw();
		host.End();
		if (choice)
			if (auto answer = decide(*choice)) return answer;
	}
}

Answer Window::AskGame(const Question& question, const CheckFolder& check) {
	if (!Open()) return {Answer::Kind::Unavailable, question.folder, false};
	GamePages pages(question, check);
	return *RunPages(surface_->host, [&] { return DrawPage(pages.Menu(), pages.View()); }, [&](Choice choice) -> std::optional<Answer> {
		if (pages.Handle(choice, surface_->host)) return std::nullopt;
		switch (choice) {
		case Choice::Continue: return Answer{Answer::Kind::Start, pages.Folder(), true};
		case Choice::Start: return Answer{Answer::Kind::Start, pages.Folder(), false};
		case Choice::Close: return Answer{};
		default: return std::nullopt;
		}
	});
}

SaveAnswer Window::AskSaveCopy(const SaveQuestion& question) {
	if (!Open()) return SaveAnswer::Unavailable;
	ui::GameMenu menu;
	const PageView page = SavePage(question);
	menu.navigation = ui::MenuNavigation("launcher");
	menu.navigation.Prefer("copy");
	return *RunPages(surface_->host, [&] { return DrawPage(menu, page); }, [](Choice choice) -> std::optional<SaveAnswer> {
		switch (choice) {
		case Choice::Copy: return SaveAnswer::Copy;
		case Choice::StartFresh: return SaveAnswer::StartFresh;
		case Choice::Close: return SaveAnswer::Close;
		default: return std::nullopt;
		}
	});
}

bool RenderPage(const Page& page, const CheckFolder& check, int width, int height, const std::wstring& png) {
	Host host(false, width, height);
	if (!host.Ready()) return false;
	std::optional<GamePages> game;
	ui::GameMenu saveMenu;
	if (const auto* question = std::get_if<Question>(&page)) game.emplace(*question, check);
	const auto view = [&] { return game ? game->View() : SavePage(std::get<SaveQuestion>(page)); };
	ui::GameMenu& menu = game ? game->Menu() : saveMenu;
	// The menu settles (its focus and fades) over a few frames before the picture is taken.
	constexpr int kFrames = 30;
	for (int frame = 0; frame < kFrames; ++frame) {
		if (host.Begin() != Host::Step::Draw) return false;
		DrawPage(menu, view());
		if (!host.End(frame + 1 == kFrames ? png : std::wstring())) return false;
	}
	return true;
}

} // namespace sfxte::launcherwindow