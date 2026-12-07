// SFxT's game under Ember's runtime (SfxtGame.hxx). Each service answers as a game without the feature would, and says
// so where a later milestone fills it in.
#include "ember/SfxtGame.hxx"

#include "ember/PlayerName.hxx"
#include "ember/SfxtCostumes.hxx"
#include "ember/SfxtSaveColours.hxx"
#include "ember/SfxtSettings.hxx"
#include "ember/SfxtOverlay.hxx"
#include "ember/RoomBattle.hxx"
#include "ember/SfxtPads.hxx"
#include "ember/SfxtReplays.hxx"
#include "ember/SfxtRoomBuild.hxx"
#include "ember/SfxtRoster.hxx"
#include "ember/SfxtShell.hxx"
#include "ember/SfxtTraining.hxx"
#include "game/BattleAddresses.hxx"
#include "game/MenuFlow.hxx"
#include "game/ModulePlace.hxx"
#include "game/VersusLaunch.hxx"
#include "pads/PadRecord.hxx"
#include "sfxt/GameData.hxx"
#include "sfxt/GameDevices.hxx"
#include "sfxt/Sfxt.hxx"
#include "sfxt/net/GameLanguage.hxx"
#include "sfxt/net/VoiceLanguage.hxx"
#include "Version.hxx"

#include "common/InstalledContent.hxx"
#include "common/GamepadBrand.hxx"
#include "common/MenuButtons.hxx"
#include "common/PadKind.hxx"
#include "common/XInputLayer.hxx"
#include "netplay/PlayerPreferencesJson.hxx"
#include "platform/AwayAlert.hxx"
#include "sf4e/sf4e__AbsentGameFeatures.hxx"
#include "sf4e/sf4e__DirectInputFilter.hxx"
#include "sf4e/sf4e__GameAdapter.hxx"
#include "ui/GameMenu.hxx"

#include <windows.h>
#include <bcrypt.h>
#include <imgui.h>

#include <array>
#include <atomic>
#include <memory>
#include <mutex>

namespace sfxte {

namespace {

using namespace ember::game;
namespace input = sf4e::input;

// FNV-1a, 64 bits: enough to tell two copies' builds apart (not a secret).
std::uint64_t Hash(const std::string& text)
{
	std::uint64_t hash = 1469598103934665603ull;
	for (const unsigned char c : text) hash = (hash ^ c) * 1099511628211ull;
	return hash;
}

class SfxtGameState final : public GameState {
public:
	const std::string& BuildId() const override { return *ReadBuildId(); }
	bool MainMenuInFront() const override { return sfxt::game::MainMenuInFront(); }
	std::string ForegroundScreen() const override { return MainMenuInFront() ? "MainMenu" : ""; }
	// The game's own language (language.cfg as the game reads it, Ember's served copy), mapped to the interface's codes;
	// Traditional Chinese has none, so Automatic follows Windows.
	std::string Language() const override
	{
		static const std::string language = [] {
			const sfxt::net::LanguageSources sources = sfxt::net::ReadLanguageSources(sfxt::game::GameFolder());
			return sfxt::net::InterfaceLanguage(sfxt::net::SeedLanguage(sources.Cfg(), sources.Registry()));
		}();
		return language;
	}
	// Every fighter, costume and colour is in every copy's data (SfxtCatalog: nothing is locked).
	// The team's custom colours from the save, for the pick the runtime sends (a Random roll's fighter included).
	sf4e::selection::SeatPayload SeatPayloadFor(const sf4e::selection::Pick& pick) const override { return costumes::PayloadFor(pick); }
	sf4e::selection::Availability FighterAvailability(int) const override
	{
		sf4e::selection::Availability all;
		all.ready = true;
		all.costumes = ~0u;
		all.colors.fill(~0u);
		all.personalActions = 0xFFFF;
		return all;
	}
	std::uint32_t Random() override
	{
		std::uint32_t value = 0;
		BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(&value), sizeof value, BCRYPT_USE_SYSTEM_PREFERRED_RNG);
		return value;
	}
	bool PlayChallengerCall(float) override { return false; }
	// The game ends as when its window is closed.
	void CloseGame() override
	{
		if (const HWND window = overlay::GameWindow()) PostMessageW(window, WM_CLOSE, 0, 0);
	}
};

input::Device Keyboard()
{
	input::Device keyboard;
	keyboard.type = input::PadKeyboard;
	keyboard.index = 0;
	keyboard.name = "Keyboard";
	keyboard.connected = true;
	return keyboard;
}

// The pad Ember's menu reads beside the keyboard: the pad pressed last when it is there, else the first connected one.
// The game's own XInput reads tell which, so a pad press still reaches Ember's menu after the keyboard moved it.
std::optional<int> PadToRead()
{
	const int pressed = sfxt::pads::PressedLast();
	if (pressed >= 0 && pressed < pads::kSlots && sfxt::pads::LastSeen(pressed).connected) return pressed;
	for (int slot = 0; slot < pads::kSlots; ++slot)
		if (sfxt::pads::LastSeen(slot).connected) return slot;
	return std::nullopt;
}

// The runtime's device as the game-device module names it. The game lists its XInput slots first, so a pad's slot is its
// device-list index and the fight entry's device; pads::kSlots bounds it (MenuPads::kEntries counts the menu entries, a
// different space that happens to be four too).
std::optional<sfxt::devices::MenuDevice> GameDeviceOf(const input::Device& device)
{
	if (device.type == input::PadKeyboard) return sfxt::devices::Keyboard{};
	if (device.type == input::PadXInput && device.index >= 0 && device.index < pads::kSlots)
		return sfxt::devices::XInputPad{device.index};
	return std::nullopt;
}
static_assert(pads::kSlots <= sfxt::devices::MenuPads::kEntries, "an XInput slot must be a fight entry's device");

// The buttons the keyboard's menu row answers for a pad press: the XInput defaults, A and B. The adapter cannot see the
// layer's per-pad Ember layout here: the library builds the row for the selected device (the keyboard) and asks this
// adapter for its buttons, so a confirm bound to another button does not take the menu back.
input::MenuButtons KeyboardRowButtons()
{
	return input::ResolveMenuButtons(input::PadXInput, nullptr, nullptr);
}

// The pad's menu buttons as Ember's shell moves the menu with them: its directions and the XInput default A and B (the
// adapter has no per-pad Ember layout here, the same limit the keyboard's row has). A new press here moves the menu last.
unsigned PadMenuBits()
{
	const std::optional<int> slot = PadToRead();
	if (!slot) return 0;
	const pads::Pad pad = pads::Read(*slot);
	return pad.directions | (pad.physical & (input::xinput::A | input::xinput::B));
}

// A menu row as snapshot.menuController reads it (the row's only consumer, sf4e__NetplayRuntime__Status): an XInput
// pad's own buttons, or, for the keyboard, the pad Ember's menu reads beside it, so a pad press can take Ember's menu
// (and its prompt latch) back after the keyboard moved it. Any other device has no row.
struct MenuRow {
	unsigned held = 0;
	unsigned physical = 0;
	input::MenuButtons buttons;
	bool connected = false;
};
MenuRow MenuRowOf(int deviceType, int deviceIndex)
{
	MenuRow row;
	if (deviceType == input::PadXInput) {
		const pads::Pad pad = pads::Read(deviceIndex);
		row.held = pad.directions;
		row.physical = pad.physical;
		row.connected = pad.connected;
	} else if (deviceType == input::PadKeyboard) {
		const std::optional<int> slot = PadToRead();
		const pads::Pad pad = slot ? pads::Read(*slot) : pads::Pad{};
		row.held = pad.directions;
		row.physical = pad.physical;
		row.buttons = KeyboardRowButtons();
		row.connected = pad.connected;
	}
	return row;
}

// XInput's connected slots as the game reads them (SfxtPads), the controller layer's pads among them (common/XInputLayer: a
// PlayStation or Switch pad, or a DirectInput stick, in a slot no real XInput pad holds), then the keyboard, which is
// always there. Ember's menu follows the device that last moved it — its menu keys against the pad's menu buttons,
// where typing does not count (MenuNavigation) — else the pad pressed last, else the first pad: a second pad, or a pad
// the system lists first that nobody holds, never leaves the player's without the menu. Capabilities::gameplayDeviceChoice
// is off: the fight's local pad entry takes this device through AssignToSide (GameDevices).
class SfxtInput final : public Input {
public:
	std::vector<input::Device> ReadDevices(bool) override
	{
		std::vector<input::Device> devices;
		for (int slot = 0; slot < pads::kSlots; ++slot) {
			const pads::Pad pad = pads::Read(slot);
			if (!pad.connected) continue;
			input::Device device;
			device.type = input::PadXInput;
			device.index = slot;
			device.name = "Controller " + std::to_string(slot + 1);
			device.connected = true;
			device.buttons = pad.physical;
			devices.push_back(device);
		}
		devices.push_back(Keyboard());
		return devices;
	}
	void ScanKeyboard(std::vector<input::Device>&) override {}
	input::Device MenuDevice(const std::vector<input::Device>& devices) override
	{
		std::array<sfxt::devices::MenuPad, pads::kSlots> menuPads{};
		std::size_t count = 0;
		for (const input::Device& device : devices) {
			if (device.type != input::PadXInput || !device.connected || count == menuPads.size()) continue;
			menuPads[count++] = {device.index, true};
		}
		// A text field owns Enter and the arrows while it is active (as SfxtShell's key handlers gate them), so the menu
		// did not move then: the navigation latch skips its keyboard bits.
		navigation_.Note(sfxt::devices::MenuNavigationBits(sf4e::ui::KeyboardMenuBits(), ImGui::GetIO().WantTextInput), PadMenuBits());
		const bool keyboardLast = navigation_.Keyboard();
		const sfxt::devices::MenuDevice chosen = sfxt::devices::ChooseMenuDevice(
			keyboardLast, sfxt::pads::PressedLast(), std::span<const sfxt::devices::MenuPad>(menuPads.data(), count));
		if (std::holds_alternative<sfxt::devices::Keyboard>(chosen)) return Keyboard();
		const int slot = std::get<sfxt::devices::XInputPad>(chosen).slot;
		for (const input::Device& device : devices)
			if (device.type == input::PadXInput && device.connected && device.index == slot) return device;
		return Keyboard();
	}
	void LogInventory(const std::vector<input::Device>& devices) override
	{
		const std::size_t count = devices.size() - 1; // the keyboard is always listed
		if (count == loggedPads_) return;
		loggedPads_ = count;
		sfxt::Log("ember: %zu pad(s) connected", count);
	}
	bool AssignToSide(const input::Device& device, int, bool) override
	{
		const std::optional<sfxt::devices::MenuDevice> menu = GameDeviceOf(device);
		if (!menu) return false;
		const sfxt::devices::MenuPads::FightAssignment given = sfxt::devices::FightMenuPads().GiveFightDevice(*menu);
		switch (given.result) {
		case sfxt::devices::MenuPads::FightAssignment::Result::Assigned:
			if (given.previous)
				sfxt::Log("pad: the fight's pad entry 0 takes device %d (was %d)", *given.device, *given.previous);
			else
				sfxt::Log("pad: the fight's pad entry 0 takes device %d", *given.device);
			return true;
		case sfxt::devices::MenuPads::FightAssignment::Result::AlreadyThere: return true;
		case sfxt::devices::MenuPads::FightAssignment::Result::NoKeyboardPress:
			// No game device names the keyboard yet: the entry keeps what it has, and the match plays on (as before this
			// change); the log line is the field diagnostic.
			sfxt::Log("pad: no keyboard press seen; the fight's pad entry 0 keeps its device");
			return true;
		case sfxt::devices::MenuPads::FightAssignment::Result::Unsupported: return false;
		}
		return false;
	}
	void ReleaseFromSide(int) override { sfxt::devices::FightMenuPads().ReleaseFightDevice(); }
	bool ReadAssignedInput(const input::Device&, int, unsigned& mapped, unsigned& raw) override
	{
		mapped = raw = 0;
		return false;
	}
	// A menu row (MenuRowOf): the keyboard's own keys reach Ember's menu as window messages, and its row still reads a
	// pad's, so a pad press takes the menu (and the fight's device) back after the keyboard moved it.
	bool ReadController(int deviceType, int deviceIndex, unsigned& held, unsigned* physical) override
	{
		const MenuRow row = MenuRowOf(deviceType, deviceIndex);
		held = row.held;
		if (physical) *physical = row.physical;
		return row.connected;
	}
	input::MenuButtons MenuButtons(int deviceType, int deviceIndex) override { return MenuRowOf(deviceType, deviceIndex).buttons; }
	// The game's DirectInput controllers, the layer's copies left out (the library's DirectInputFilter, pads/GameImports).
	std::vector<sf4e::gamepads::NativeController> NativeControllers() override { return sf4e::DirectInputFilter::ReadControllers(); }
	bool MenuTakesPads() override { return ShellTakesPads(); }
	// The Controllers page and its pad wizard are not offered (SettingsFeatures::padLayer is off, as in SFV Ember: SFxT
	// has no button layouts of Ember's), so the runtime lists the devices themselves: a layer pad is named by PadInSlot
	// and drawn with its own prompts by BrandForDevice.
	sf4e::Gamepads::LayerFrame ReadPadLayer() override { return {}; }
	std::optional<sf4e::gamepads::Identity> PadInSlot(int slot) override
	{
		const std::optional<sf4e::gamepads::Pad> pad = sf4e::gamepads::xinput_layer::PadInSlot(slot);
		return pad ? std::make_optional(pad->identity) : std::nullopt;
	}
	sf4e::gamepads::PromptBrand BrandForDevice(int deviceType, int slot) override
	{
		const std::optional<sf4e::gamepads::Pad> pad = deviceType == input::PadXInput ? sf4e::gamepads::xinput_layer::PadInSlot(slot) : std::nullopt;
		return sf4e::gamepads::GameplayBrand(deviceType, pad ? &*pad : nullptr);
	}
	void SetLayouts(std::vector<sf4e::gamepads::StoredLayout>) override {}
	void SetupPrompt(const sf4e::gamepads::Identity&) override {}
	void BeginSetup(const sf4e::gamepads::Identity&, unsigned) override {}
	void ControlSetup(sf4e::gamepads::SetupCommand, int) override {}
	std::optional<std::string> SaveSetup() override { return std::nullopt; }

private:
	std::size_t loggedPads_ = ~std::size_t{0};
	sfxt::devices::MenuNavigation navigation_;
};

// The preferences go to Ember's settings through the process's one writer (SfxtSettings.hxx), as SFV Ember's do. A test
// copy (PlayerName.hxx) keeps its own name out of them.
class SfxtPreferences final : public Preferences {
public:
	Device SavedGameplayDevice() override { return {input::PadXInput, 0, std::nullopt}; }
	std::optional<sf4e::gamepads::Identity> SavedDeviceIdentity() override { return std::nullopt; }
	bool SaveGameplayDevice(int, int, const std::optional<sf4e::gamepads::Identity>&) override { return false; }
	bool Save(const sf4e::netplay::PlayerPreferences& preferences) override { return Queue(preferences) != 0; }
	std::uint64_t Queue(const sf4e::netplay::PlayerPreferences& preferences) override
	{
		if (!preferences.Valid()) return 0;
		nlohmann::json values = sf4e::netplay::PlayerPreferencesJson(preferences);
		if (TestCopy()) values.erase("displayName");
		return settings::QueueLauncher(std::move(values));
	}
	bool Saved(std::uint64_t revision) override { return settings::LauncherSaved(revision); }
	bool Pending() override { return settings::Pending(); }
	std::string Error() override { return settings::Error(); }
};

// No Steam (the community build has none), no custom content, no self-test.
class SfxtServices final : public Services {
public:
	sf4e::SteamId LocalSteamId() override { return {}; }
	bool SteamOverlayAvailable() override { return false; }
	bool OpenSteamProfile(const sf4e::SteamId&) override { return false; }
	std::vector<std::uint8_t> SteamSessionTicket() override { return {}; }
	void AnnounceAway(bool sound, int volumePercent, const char* what) override { sf4e::platform::AnnounceAway(overlay::GameWindow(), sound, volumePercent, what); }
	sf4e::selection::InstalledContentPtr InstalledContent() override
	{
		return std::make_shared<const sf4e::selection::InstalledContent>();
	}
	unsigned long long LogLinesDropped() override { return 0; }
	bool SelfTestRunning() override { return false; }
	void SelfTestTick(bool, const std::string&) override {}
	void SelfTestInput(int, unsigned&, unsigned&) override {}
};

// Of Settings' game rows, Help's "F10 or Start" hint and the Player page's Borderless: SFxT Ember has none of Ember's
// other input and display fixes, pad layer, keyboard device, challenger call or pictures yet. Training from Home and a
// room's Wait in Training are on
// (SfxtTraining, docs/design/EMBER_TRAINING.md), with the lab SFV Ember's has: the input history and the classic meter's
// input lanes (the lab's words: SfxtTrainingLab), and the guard pose before a hit drawn apart from blockstun
// (SfxtMeterSample: the guard pose states against the Guard state). Watching a table's games is on: a room's Watch and
// its queue, whose members watch the game they wait out (ember/RoomWatch, docs/design/EMBER_SPECTATE.md, "The room: watchers and the seat queue", caps.spectators).
// Replays are on (SfxtReplays, docs/design/EMBER_REPLAYS.md section 6): the Replays screen lists every room match this PC
// fought, watches one again, keeps it and shows its file, and Stop watching (the pad's View, Esc) leaves a replay
// before its end, SFxT having no pause menu of its own over its replays; the game's replay list, video, meter, inputs,
// seek, takeover and the public archive stay off.
Capabilities SfxtCapabilities()
{
	Capabilities caps;
	caps.settingsFeatures.shortcutHint = true;
	// Borderless (src/ember/SfxtDisplayWindow) is offered; its row's words are the shell's fill (SfxtShell's FillView:
	// SFxT keeps the game's own resolution in a window over its monitor, where SF4 draws at the monitor's 16:9 size).
	caps.settingsFeatures.borderless = true;
	caps.spectators = true;
	caps.training = true;
	caps.trainingFeatures.inputHistory = true;
	caps.trainingFeatures.classicInputs = true;
	caps.trainingFeatures.proximityGuard = true;
	caps.replays = true;
	caps.replayStop = true;
	return caps;
}

// Auto delay's bands: SF4's (1 frame through 80 ms, then one more per 70 ms). SFV's {100, 33}, the first choice, picked
// 1 frame between 81 and 100 ms where SF4 picks 2; measured at a 100 ms round trip (EMBER_NETPLAY_RUNS.md part 8, r6),
// delay 1 rolled back 22 % more often and deeper (mean depth 2.2 against 1.4), with six times the corrections a player
// sees (a fighter moved by more than 0.1: 23-31 per battle against 3-5): not clearly fine, so SF4's.
constexpr sf4e::InputDelayBands kSfxtDelayBands = sf4e::Sf4InputDelayBands;

SfxtGameState s_state;
SfxtInput s_input;
SfxtPreferences s_preferences;
SfxtServices s_services;
NoThemes s_themes;
NoMusic s_music;
const Adapter s_game = {SfxtCapabilities(), kSfxtDelayBands, s_state, RoomBattles(), s_input, s_preferences, s_services,
	SfxtTrainingService(), SfxtReplaysService(), s_themes, s_music};

} // namespace

const std::string* ReadBuildId()
{
	static std::once_flag made;
	static std::string id;
	static std::atomic<bool> ready{false};
	if (ready.load(std::memory_order_acquire)) return &id;
	const std::string* data = sfxt::ReadDataFingerprint();
	if (!data) return nullptr;
	std::call_once(made, [data] {
		// The game data's fingerprint carries the voice language, voices in the sim and the guests (EMBER_VERSUS_RE Q7); the
		// Versus Setting's forced fields are named by their version, or "none" when this build cannot launch a battle.
		const char* setting = sfxt::game::VersusLaunchAvailable() ? sfxt::game::kVersusSettingFormat : "versus-setting/none";
		const char* exe = sfxt::game::Name(std::get<sfxt::game::ExeBuild>(sfxt::game::RunningExe()));
		const std::string parts = std::string(exe) + "|" + *data + "|" + roster::Fingerprint() + "|" + setting;
		id = room::BuildId(Hash(parts));
		sfxt::Log("ember: build id %s (exe %s, game data %s, roster %s, %s)", id.c_str(), exe, data->c_str(),
			roster::Fingerprint(), setting);
		ready.store(true, std::memory_order_release);
	});
	return &id;
}

} // namespace sfxte

namespace ember::game {
const Adapter& Game() { return sfxte::s_game; }
} // namespace ember::game
