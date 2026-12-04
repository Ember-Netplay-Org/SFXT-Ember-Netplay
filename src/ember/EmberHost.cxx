// Ember's runtime hosted in SFxT, and the shell side's composition (EmberHost.hxx).
#include "ember/EmberHost.hxx"

#include "ember/DevRoom.hxx"
#include "ember/RoomBattle.hxx"
#include "ember/SfxtCostumes.hxx"
#include "ember/SfxtGame.hxx"
#include "ember/SfxtOverlay.hxx"
#include "ember/SfxtShell.hxx"
#include "game/D3D9Hooks.hxx"
#include "game/FramePart.hxx"
#include "game/MainMenuItems.hxx"
#include "game/MenuFlow.hxx"
#include "game/MenuPadHold.hxx"
#include "game/ModulePlace.hxx"
#include "sfxt/Sfxt.hxx"

#include "common/GameCatalog.hxx"
#include "common/sf4e__NetplayConfig.hxx"
#include "netplay/SettingsStore.hxx"
#include "platform/HelperProcess.hxx"
#include "sf4e/sf4e__NetplayFacade.hxx"
#include "sf4e/sf4e__RuntimeEvents.hxx"
#include "sf4e/sf4e__RuntimeTick.hxx"

#include <nlohmann/json.hpp>
#include <spdlog/sinks/callback_sink.h>
#include <spdlog/spdlog.h>

#include <detours/detours.h>

#include <windows.h>

#include <atomic>
#include <cstring>
#include <memory>
#include <variant>
#include <string>

namespace sfxte {

namespace {

namespace facade = sf4e::NetplayFacade;

enum class HostState { WaitingForMenu, WaitingForGameData, Running, Refused, Stopped };

std::atomic<HostState> s_state{HostState::WaitingForMenu};
SidecarLayer s_layer;
// Kept for the process's life: its job ends the helper with the game.
sf4e::platform::HelperProcess* s_helper;
// How long the exit waits for the room to hear this copy leave.
constexpr ULONGLONG kLeaveWaitMs = 2000;
// The thread that presents the game's frames (the game thread: the sidecar turns the render thread off), the one Ember's
// tick runs on.
std::atomic<DWORD> s_gameThread{0};

// The game's own update runs by itself: Ember's tick polls the runtime and the room's battle (SfxtBattle).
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

// The name this copy plays under: a test copy's own (SFXT_NAME, the two-copy rig's player1 and player2), else the
// profile's saved one; empty plays as "Player". The launcher does not give a first start a name of its own yet.
std::string PlayerName()
{
	char test[64] = {};
	if (GetEnvironmentVariableA("SFXT_NAME", test, sizeof test) && *test) return test;
	const sf4e::netplay::SettingsStore store(sf4e::netplay::SettingsStore::DefaultDirectory());
	nlohmann::json saved;
	std::string error;
	if (!store.LoadLauncher(saved, error)) return {};
	const auto name = saved.find("displayName");
	return name != saved.end() && name->is_string() ? name->get<std::string>() : std::string();
}

void StartHelper()
{
	s_helper = new sf4e::platform::HelperProcess();
	const std::wstring exe = sfxt::game::SidecarFolder() + L"\\sf4-net.exe";
	if (s_helper->Start(exe, GetCurrentProcessId())) {
		facade::ConfigureHelper(s_helper->Bootstrap(), 0);
		sfxt::Log("ember: started sf4-net.exe (pid %lu)", s_helper->Bootstrap().helperPid);
	} else {
		// The runtime starts anyway and shows the helper as unavailable.
		sfxt::Log("ember: could not start %ls (error %lu)", exe.c_str(), s_helper->LastError());
		facade::ConfigureHelper({}, s_helper->LastError());
	}
}

// The first main-menu frames: the build id (which waits for the game data's fingerprint), then the helper and the
// runtime.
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
	StartHelper();
	sf4e::NetplayConfig config;
	const std::string name = PlayerName();
	strncpy_s(config.displayName, name.c_str(), _TRUNCATE);
	config.editionSelect = 0; // SFxT has no editions
	facade::InitFromPayload(config);
	facade::StartHelper();
	facade::NotifyRuntimeGameReady();
	facade::NoteGameWindow(overlay::GameWindow());
	// The main menu is in front: the game's screens are up.
	facade::NotifyRuntimeEventSystemReady();
	s_state = HostState::Running;
	sfxt::Log("ember: the runtime runs as \"%s\"", name.empty() ? "Player" : name.c_str());
}

void Frame(IDirect3DDevice9* device)
{
	s_gameThread = GetCurrentThreadId();
	const sfxt::game::InPart presenting(sfxt::game::FramePart::Present);
	costumes::Frame(device);
	if (s_layer.framePump) s_layer.framePump();
	const HostState state = s_state;
	if ((state == HostState::WaitingForMenu || state == HostState::WaitingForGameData) && sfxt::game::MainMenuInFront()) TryStart();
	if (s_state == HostState::Running) {
		const sfxt::game::InPart ticking(sfxt::game::FramePart::EmberTick);
		ember::Tick(s_tick);
		TickDevRoom();
	}
	{
		const sfxt::game::InPart drawing(sfxt::game::FramePart::OverlayDraw);
		overlay::Frame(device);
	}
	if (s_layer.frameDrawn) s_layer.frameDrawn(device);
}

sf4e::netplay::RoomState RoomNow()
{
	return facade::GetRuntimeSnapshotShared()->session.room;
}

// The game ends (its window's WM_CLOSE, or its own Quit, which ends in ExitProcess): the player leaves the room as Leave
// room does, so the other members see this copy leave rather than lose it, with the tick run until the room has heard
// it (by this thread when it is the game thread, else by the game thread's own frames); then, as SF4's fMain::Destroy
// does, the session ends, the helper stops and the settings still queued are written.
void Exit()
{
	if (s_state != HostState::Running) return;
	if (RoomNow() != sf4e::netplay::RoomState::Idle) {
		const bool gameThread = GetCurrentThreadId() == s_gameThread;
		facade::SubmitRuntimeCommand(sf4e::commands::LeaveRoom{facade::GetRuntimeSnapshotShared()->session.generation});
		for (const ULONGLONG since = GetTickCount64(); RoomNow() != sf4e::netplay::RoomState::Idle && GetTickCount64() - since < kLeaveWaitMs;) {
			if (gameThread) ember::Tick(s_tick);
			Sleep(16);
		}
	}
	const bool left = RoomNow() == sf4e::netplay::RoomState::Idle;
	s_state = HostState::Stopped;
	facade::ShutdownNetplay(true);
	facade::StopHelper();
	StopPreferences();
	sfxt::Log("ember: %s, stopped the helper and saved the settings for the game's exit",
		left ? "out of any room" : "the room was not left in time");
}

// The game's own Quit (and a process end after its window closed) goes through ExitProcess; the room is left first.
using ExitProcessFn = void(WINAPI*)(UINT code);
ExitProcessFn s_exitProcess;
void WINAPI ExitProcessDetour(UINT code)
{
	sfxt::Log("ember: the game exits (ExitProcess %u on the %s thread)", code, GetCurrentThreadId() == s_gameThread ? "game" : "another");
	Exit();
	sfxt::FlushLog();
	s_exitProcess(code);
}

} // namespace

bool EmberRuntimeRunning()
{
	return s_state == HostState::Running;
}

bool InstallEmber(const SidecarLayer& layer, bool hookD3D9, bool presentHook)
{
	if (!hookD3D9) return true;
	s_layer = layer;
	sfxt::game::SetMenuPadOwner(&HoldsMenuPads);
	// The game's LIVE Battle item leads into its own online menus, which Ember's offline xlive leaves searching forever:
	// Ember takes it (game/MainMenuItems).
	const sfxt::game::DetectResult build = sfxt::game::Detect(sfxt::game::MainImage());
	const auto* exe = std::get_if<sfxt::game::ExeBuild>(&build);
	const bool routed = exe && sfxt::game::RouteLiveBattleItem(sfxt::game::MainMenuTableFor(*exe), &TakeMainMenuItem);
	sfxt::Log("ember: the main menu's LIVE Battle item %s", routed ? "opens Online play" : "could not be taken: it stays the game's");
	s_exitProcess = reinterpret_cast<ExitProcessFn>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "ExitProcess"));
	if (!s_exitProcess || DetourAttach(reinterpret_cast<PVOID*>(&s_exitProcess), reinterpret_cast<PVOID>(&ExitProcessDetour)) != NO_ERROR)
		sfxt::Log("ember: ExitProcess could not be hooked: the game's Quit does not leave the room");
	overlay::OverlayUi ui = ShellUi();
	ui.developer = layer.developer;
	ui.closing = &Exit;
	overlay::SetOverlayUi(std::move(ui));
	sfxt::game::D3D9Frames frames;
	frames.created = &overlay::DeviceCreated;
	frames.present = &Frame;
	frames.beforeReset = &overlay::BeforeReset;
	frames.afterReset = &overlay::AfterReset;
	frames.note = &NoteD3D9;
	return sfxt::game::AttachD3D9(frames, presentHook);
}

} // namespace sfxte
