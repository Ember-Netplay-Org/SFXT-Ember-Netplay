// Ember's runtime hosted in SFxT, and the shell side's composition (EmberHost.hxx).
#include "ember/EmberHost.hxx"

#include "ember/PlayerName.hxx"
#include "ember/ReplayAudio.hxx"
#include "ember/ReplayVideo.hxx"
#include "ember/RoomBattle.hxx"
#include "ember/SfxtCostumes.hxx"
#include "ember/SfxtDisplayWindow.hxx"
#include "ember/SfxtGame.hxx"
#include "ember/SfxtOverlay.hxx"
#include "ember/SfxtPickStore.hxx"
#include "ember/SfxtSettings.hxx"
#include "ember/SfxtReplays.hxx"
#include "ember/SfxtShell.hxx"
#include "ember/SfxtTraining.hxx"
#include "ember/SfxtTrainingBattle.hxx"
#include "ember/SfxtTrainingHost.hxx"
#include "game/BattleDriver.hxx"
#include "game/D3D9Hooks.hxx"
#include "game/DisplayMode.hxx"
#include "game/FramePart.hxx"
#include "game/GameErrorBox.hxx"
#include "game/HookSet.hxx"
#include "game/MainMenuItems.hxx"
#include "game/MenuFlow.hxx"
#include "game/MenuPadHold.hxx"
#include "game/ModulePlace.hxx"
#include "sfxt/Sfxt.hxx"

#include "common/GameCatalog.hxx"
#include "common/Localization.hxx"
#include "common/XInputLayerThread.hxx"
#include "common/sf4e__NetplayConfig.hxx"
#include "platform/HelperProcess.hxx"
#include "sf4e/sf4e__NetplayFacade.hxx"
#include "sf4e/sf4e__RuntimeEvents.hxx"
#include "sf4e/sf4e__RuntimeTick.hxx"

#include <spdlog/sinks/callback_sink.h>
#include <spdlog/spdlog.h>

#include <windows.h>
#include <d3d9.h>

#include <atomic>
#include <cstring>
#include <memory>
#include <variant>
#include <string>

namespace sfxte {

namespace {

namespace facade = sf4e::NetplayFacade;

// Off: Ember is not installed (SFXT_OVERLAY=0, or before DllMain's InstallEmber).
enum class HostState { Off, WaitingForMenu, WaitingForGameData, StartingHelper, Running, Refused, Stopped };

std::atomic<HostState> s_state{HostState::Off};
SidecarLayer s_layer;
std::wstring s_dataDir;
// Kept for the process's life: its job ends the helper with the game. Made on a thread of its own from the sidecar's
// start (StartEmberHelper), as SF4 Ember's launcher starts it beside the game: the process is made while the game boots,
// so the main menu seldom waits on it. CreateProcess of sf4-net.exe can stall for seconds on Windows (the shim engine, an
// antivirus scan) and once never returned (the costume lane's native-Windows start, 2026-12-04), and under Proton on a
// busy machine it has taken up to 55 s; the game thread never waits on it, and the main menu says Ember is starting
// (EmberStarting) until the runtime runs.
sf4e::platform::HelperProcess* s_helper;
struct HelperStart {
	std::atomic<bool> done{false};
	bool started = false;   // read after `done`
	ULONGLONG askedMs = 0;  // the sidecar's start
	ULONGLONG beganMs = 0;  // the thread's first moment, read after `done`
	ULONGLONG madeMs = 0;   // HelperProcess::Start returned, read after `done`
	ULONGLONG neededMs = 0; // the main menu first waited for it (game thread)
} s_helperStart;
constexpr ULONGLONG kHelperSlowMs = 5000;
// Ember's text catalogs have been read (StartEmberHelper's second thread).
std::atomic<bool> s_textRead{false};
// How long the exit waits for the room to hear this copy leave.
constexpr ULONGLONG kLeaveWaitMs = 2000;
// The thread that presents the game's frames (the game thread: the sidecar turns the render thread off), the one Ember's
// tick runs on.
std::atomic<DWORD> s_gameThread{0};

// The game's own update runs by itself: Ember's tick polls the runtime and the room's battle (RoomBattle).
class SfxtTick final : public ember::GameTick {
public:
	void PollBattle() override { sfxte::RoomBattles().Poll(); }
	void UpdateGame() override {}
};
SfxtTick s_tick;

void NoteD3D9(const char* line)
{
	sfxt::Log("%s", line);
}

// The device's own steps, the display window's and the overlay's together: the Borderless parameters before each Reset
// and the window laid out after it, and the overlay's drawing and release around the same device.
void DeviceCreated(IDirect3DDevice9* device, HWND window)
{
	display::DeviceCreated(device, window);
	overlay::DeviceCreated(device, window);
}

void DeviceReset(IDirect3DDevice9* device, HRESULT result)
{
	display::ResetFinished(device, result);
	overlay::AfterReset(device, result);
}

// The runtime's spdlog lines, in sfxt.log.
void RouteRuntimeLog()
{
	auto sink = std::make_shared<spdlog::sinks::callback_sink_mt>([](const spdlog::details::log_msg& message) {
		const spdlog::string_view_t level = spdlog::level::to_string_view(message.level);
		sfxt::Log("ember %.*s: %.*s", static_cast<int>(level.size()), level.data(), static_cast<int>(message.payload.size()),
			message.payload.data());
	});
	auto logger = std::make_shared<spdlog::logger>("ember", std::move(sink));
	logger->set_level(spdlog::level::info);
	spdlog::set_default_logger(std::move(logger));
}

std::wstring HelperExe()
{
	return sfxt::game::SidecarFolder() + L"\\sf4-net.exe";
}

// The helper's result handed to the runtime (game thread, once `done`), then the runtime starts.
void StartRuntime()
{
	const HelperStart& h = s_helperStart;
	const ULONGLONG waited = GetTickCount64() - h.neededMs;
	if (h.started) {
		facade::ConfigureHelper(s_helper->Bootstrap(), 0);
		sfxt::Log("ember: started sf4-net.exe (pid %lu) in %llu ms (its thread began %llu ms after the sidecar's start); the main menu "
			"waited %llu ms for it", s_helper->Bootstrap().helperPid, h.madeMs - h.beganMs, h.beganMs - h.askedMs, waited);
	} else {
		// The runtime starts anyway and shows the helper as unavailable.
		sfxt::Log("ember: could not start %ls (error %lu, after %llu ms; the main menu waited %llu ms)", HelperExe().c_str(),
			s_helper->LastError(), h.madeMs - h.beganMs, waited);
		facade::ConfigureHelper({}, s_helper->LastError());
	}
	const ULONGLONG began = GetTickCount64();
	sf4e::NetplayConfig config;
	const std::string& name = PlayerName();
	strncpy_s(config.displayName, name.c_str(), _TRUNCATE);
	config.editionSelect = 0; // SFxT has no editions
	facade::InitFromPayload(config);
	facade::StartHelper();
	facade::NotifyRuntimeGameReady();
	facade::NoteGameWindow(overlay::GameWindow());
	// The main menu is in front: the game's screens are up.
	facade::NotifyRuntimeEventSystemReady();
	s_state = HostState::Running;
	sfxt::Log("ember: the runtime runs as \"%s\" (its start took %llu ms of the game thread)", name.empty() ? "Player" : name.c_str(),
		GetTickCount64() - began);
}

// The helper's process is being made: the runtime starts once it is (the game goes on meanwhile).
void AwaitHelper()
{
	if (s_helperStart.done) return StartRuntime();
	static bool slowSaid = false;
	if (!slowSaid && GetTickCount64() - s_helperStart.neededMs > kHelperSlowMs) {
		slowSaid = true;
		sfxt::Log("ember: the main menu has waited %llu ms for sf4-net.exe (asked %llu ms ago, at the sidecar's start); the game goes "
			"on meanwhile", kHelperSlowMs, GetTickCount64() - s_helperStart.askedMs);
	}
}

// The first main-menu frames: the build id (which waits for the game data's fingerprint), then, once the helper's process
// (asked for at the sidecar's start) is up, the runtime.
void TryStart()
{
	if (!ReadBuildId()) {
		if (s_state != HostState::WaitingForGameData) sfxt::Log("ember: waiting for the game data's fingerprint");
		s_state = HostState::WaitingForGameData;
		return;
	}
	if (!ember::Usable(ember::Catalog())) {
		s_state = HostState::Refused;
		sfxt::Log("ember: the runtime does not start: the catalog is not usable");
		return;
	}
	RouteRuntimeLog();
	s_helperStart.neededMs = GetTickCount64();
	s_state = HostState::StartingHelper;
}

sf4e::netplay::RoomState RoomNow()
{
	return facade::GetRuntimeSnapshotShared()->session.room;
}

// The game ends (its window's WM_CLOSE, or its own Quit, which ends in ExitProcess): the player leaves the room as Leave
// room does, so the other members see this copy leave rather than lose it, with the tick run until the room has heard
// it; then, as SF4's fMain::Destroy does, the session ends, the helper stops and the settings still queued are written.
// Game thread only, outside Ember's tick: the runtime and the room's battle are the game thread's (Frame).
void RunExit()
{
	if (s_state != HostState::Running) return;
	if (RoomNow() != sf4e::netplay::RoomState::Idle) {
		facade::SubmitRuntimeCommand(sf4e::commands::LeaveRoom{facade::GetRuntimeSnapshotShared()->session.generation});
		for (const ULONGLONG since = GetTickCount64(); RoomNow() != sf4e::netplay::RoomState::Idle && GetTickCount64() - since < kLeaveWaitMs;) {
			ember::Tick(s_tick);
			Sleep(16);
		}
	}
	const bool left = RoomNow() == sf4e::netplay::RoomState::Idle;
	s_state = HostState::Stopped;
	facade::ShutdownNetplay(true);
	facade::StopHelper();
	settings::Stop();
	sfxt::Log("ember: %s, stopped the helper and saved the settings for the game's exit",
		left ? "out of any room" : "the room was not left in time");
}

// An exit asked on another thread (the game's Quit can end in ExitProcess on any of its threads): the game thread runs it
// at the start of its next frame (Frame) and says when it is done; the asking thread waits at most kExitHandOverMs. If
// the game thread does not come (it is stuck, or the one waiting on this thread), nothing of the runtime is touched from
// here: the process ends, its job ends the helper, and the room loses this copy instead of hearing it leave.
struct ExitHandOver {
	std::atomic<bool> asked{false};
	HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
} s_exitHandOver;
constexpr DWORD kExitHandOverMs = kLeaveWaitMs + 1000;

void Exit()
{
	if (s_state != HostState::Running) return;
	if (GetCurrentThreadId() == s_gameThread) return RunExit();
	s_exitHandOver.asked = true;
	if (s_exitHandOver.done && WaitForSingleObject(s_exitHandOver.done, kExitHandOverMs) == WAIT_OBJECT_0) return;
	sfxt::Log("ember: the game thread did not run the exit within %lu ms: the room loses this copy, the helper ends with the process",
		kExitHandOverMs);
}

// The game thread's turn at an exit another thread asked for (Exit), before anything else of the frame.
void TakeExitHandOver()
{
	if (!s_exitHandOver.asked.exchange(false)) return;
	RunExit();
	if (s_exitHandOver.done) SetEvent(s_exitHandOver.done);
}

// The game's own Quit (and a process end after its window closed) goes through ExitProcess; the room is left first, then
// the controller layer lets its pads go.
using ExitProcessFn = void(WINAPI*)(UINT code);
ExitProcessFn s_exitProcess;
void WINAPI ExitProcessDetour(UINT code)
{
	sfxt::Log("ember: the game exits (ExitProcess %u on %s)", code, GetCurrentThreadId() == s_gameThread ? "the game thread" : "another thread");
	Exit();
	sf4e::gamepads::xinput_layer::StopLayer(); // the pads' motors and lights let go, SDL quit on its own thread
	sfxt::FlushLog();
	s_exitProcess(code);
}

void Frame(IDirect3DDevice9* device)
{
	s_gameThread = GetCurrentThreadId();
	TakeExitHandOver();
	const sfxt::game::InPart presenting(sfxt::game::FramePart::Present);
	{
		const sfxt::game::InPart visiting(sfxt::game::FramePart::Costumes);
		costumes::Frame(device);
	}
	if (s_layer.framePump) s_layer.framePump();
	{
		const sfxt::game::InPart starting(sfxt::game::FramePart::EmberStart);
		const HostState state = s_state;
		if ((state == HostState::WaitingForMenu || state == HostState::WaitingForGameData) && sfxt::game::MainMenuInFront()) TryStart();
		else if (state == HostState::StartingHelper) AwaitHelper();
	}
	if (s_state == HostState::Running) {
		const sfxt::game::InPart ticking(sfxt::game::FramePart::EmberTick);
		ember::Tick(s_tick);
		TrainingFrame();
		if (s_layer.afterTick) s_layer.afterTick();
	}
	{
		const sfxt::game::InPart drawing(sfxt::game::FramePart::OverlayDraw);
		// Keep the room's connection overlay visible over a clean back buffer.
		if (device && sfxte::RoomBattles().WaitingForFirstFrame())
			device->Clear(0, nullptr, D3DCLEAR_TARGET, D3DCOLOR_XRGB(0, 0, 0), 1, 0);
		overlay::Frame(device);
	}
	if (s_layer.frameDrawn) s_layer.frameDrawn(device);
	// The replay's video export captures the presented frame after the overlay's caption is drawn into it.
	video::Frame(device);
}

} // namespace

bool EmberRuntimeRunning()
{
	return s_state == HostState::Running;
}

bool EmberStarting()
{
	return s_textRead && (s_state == HostState::WaitingForGameData || s_state == HostState::StartingHelper);
}

// The helper's process, made on a thread of its own (from DllMain: the thread runs once the loader lets it); the game
// thread reads the result once `done` is set. A second thread reads Ember's text catalogs meanwhile (the library parses
// all of them at the first text asked for: seconds on a busy PC), so neither the main menu's notice nor the runtime's
// start parses them on the game thread.
void StartEmberHelper()
{
	if (s_state == HostState::Off) return;
	s_helper = new sf4e::platform::HelperProcess();
	s_helperStart.askedMs = GetTickCount64();
	const HANDLE thread = CreateThread(nullptr, 0, [](void*) -> DWORD {
		s_helperStart.beganMs = GetTickCount64();
		s_helperStart.started = s_helper->Start(HelperExe(), GetCurrentProcessId(), false, s_dataDir);
		s_helperStart.madeMs = GetTickCount64();
		s_helperStart.done = true;
		return 0;
	}, nullptr, 0, nullptr);
	const HANDLE text = CreateThread(nullptr, 0, [](void*) -> DWORD {
		const ULONGLONG read = GetTickCount64();
		sf4e::loc::T("runtime.ember_starting");
		sfxt::Log("ember: the text catalogs read in %llu ms, off the game thread", GetTickCount64() - read);
		s_textRead = true;
		return 0;
	}, nullptr, 0, nullptr);
	if (text) CloseHandle(text);
	if (thread) return void(CloseHandle(thread));
	// No thread: the runtime starts without its helper (started stays false).
	sfxt::Log("ember: no thread to start sf4-net.exe on (error %lu)", GetLastError());
	s_helperStart.done = true;
}

void InstallEmber(sfxt::game::HookSet& hooks, const SidecarLayer& layer, bool hookD3D9, bool presentHook,
                  std::wstring dataDir)
{
	UseTestName(layer.testName); // before xlive asks for the name, in the game's first GFWL call
	UseRigPickFile(layer.rigPickFile);
	UseShellDevelopment(layer);
	if (!hookD3D9) return;
	s_state = HostState::WaitingForMenu;
	s_layer = layer;
	s_dataDir = std::move(dataDir);
	sfxt::game::SetMenuPadOwner(&HoldsMenuPads);
	// The game's LIVE Battle item leads into its own online menus, which Ember's offline xlive leaves searching forever:
	// Ember takes it (game/MainMenuItems). Its error box becomes visible and logged (game/GameErrorBox). Its display mode
	// follows the player's Borderless (game/DisplayMode, SfxtDisplayWindow).
	const auto* exe = std::get_if<sfxt::game::ExeBuild>(&sfxt::game::RunningExe());
	if (exe) {
		const sfxt::game::PortAddresses& port = sfxt::game::PortAddressesFor(*exe);
		video::audio::Attach(hooks, port.audio);
		static const auto* addresses = sfxt::game::BattleAddressesFor(*exe);
		sfxt::game::SetUpdateWatch([](void* system) {
			ObserveReplay(system, *addresses);
			ObserveTraining(system, *addresses);
		});
		InstallTrainingBattle();
		sfxt::game::RouteLiveBattleItem(hooks, port.liveBattle, &TakeMainMenuItem);
		sfxt::game::AttachErrorBox(hooks, port.errors, &NoteD3D9);
		sfxt::game::AttachDisplayMode(hooks, port.display, display::ModeRequested, display::SavedFullScreen);
	}
	// The game's Quit leaves the room through ExitProcess's detour.
	s_exitProcess = reinterpret_cast<ExitProcessFn>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "ExitProcess"));
	hooks.AttachSystem(reinterpret_cast<void**>(&s_exitProcess), reinterpret_cast<void*>(&ExitProcessDetour), "ExitProcess");
	InstallTrainingHost(); // the lab's controls and HUD over them (SfxtTrainingHost)
	overlay::OverlayUi ui = ShellUi();
	ui.developer = layer.developer;
	ui.artRoot = layer.artRoot;
	ui.closing = &Exit;
	overlay::SetOverlayUi(std::move(ui));
	sfxt::game::D3D9Frames frames;
	frames.created = &DeviceCreated;
	frames.present = &Frame;
	frames.beforeReset = &overlay::BeforeReset;
	frames.afterReset = &DeviceReset;
	frames.presentParameters = &display::PresentParameters;
	frames.note = &NoteD3D9;
	sfxt::game::AttachD3D9(hooks, frames, presentHook);
}

} // namespace sfxte
