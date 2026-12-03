// SFxT's game under Ember's runtime (SfxtGame.hxx). Each service answers as a game without the feature would, and says
// so where a later milestone fills it in.
#include "ember/SfxtGame.hxx"

#include "ember/SfxtOverlay.hxx"
#include "ember/SfxtPads.hxx"
#include "ember/SfxtRoster.hxx"
#include "ember/SfxtShell.hxx"
#include "sfxt/GameData.hxx"
#include "sfxt/Sfxt.hxx"
#include "Version.hxx"

#include "common/InstalledContent.hxx"
#include "common/PadKind.hxx"
#include "netplay/PlayerPreferencesJson.hxx"
#include "netplay/SettingsStore.hxx"
#include "netplay/SettingsWriter.hxx"
#include "sf4e/sf4e__AbsentGameFeatures.hxx"
#include "sf4e/sf4e__GameAdapter.hxx"

#include <windows.h>
#include <bcrypt.h>

#include <atomic>
#include <cstdio>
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
	bool MainMenuInFront() const override { return sfxt::MainMenuTakesInputNow(); }
	std::string ForegroundScreen() const override { return MainMenuInFront() ? "MainMenu" : ""; }
	// Not read from the game yet: Automatic follows Windows.
	std::string Language() const override { return {}; }
	// Every fighter, costume and colour is in every copy's data (SfxtCatalog: nothing is locked).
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

// No battle yet (M3 starts it from the room's match, EMBER_SHELL.md): a match is refused, with the runtime's own notice,
// and nothing is ever live.
class SfxtBattle final : public Battle {
public:
	Entry Enter() override
	{
		sfxt::Log("ember: the room's match cannot start here yet: SFxT Ember does not start a battle from a room in this build");
		return Entry::Rejected(EntryRefusal::UnsupportedMatch);
	}
	void OnSessionSynced() override {}
	void DropNextBattle() override {}
	bool Live() const override { return false; }
	void Retire(const char*) override {}
	void Abort(const char*, sf4e::NoticeSeverity, bool) override {}
	void Fail() override {}
	bool ResultHeld() const override { return false; }
	bool ResultScreenShown() const override { return false; }
	sf4e::room::MatchResult GameResult() const override { return sf4e::room::MatchResult::Abort; }
	unsigned RematchChoices() const override { return 0; }
	unsigned RematchDeclines() const override { return 0; }
	unsigned GamesPlayedInPlace() const override { return 0; }
	LinkSample Sample() const override { return {}; }
	int DisconnectCountdownMs() const override { return -1; }
	unsigned RecentRollbackFrames() const override { return 0; }
	sf4e::GamePing::Summary PingSummary() const override { return {}; }
	sf4e::RollbackHud::Totals RollbackTotals() const override { return {}; }
	void PollTelemetry() override {}
	void ResetPacing() override {}
	std::size_t SpectatorStreams() const override { return 0; }
	bool DrainingSpectators() const override { return false; }
	void SetDrainingSpectators(bool) override {}
	bool SpectatorBacklog(int&) const override { return false; }
	int VerificationHeldAt() const override { return -1; }
	void ClearVerification() override {}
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

// XInput's connected slots (SfxtPads), then the keyboard, which is always there. Ember's menu follows the pad pressed
// last (the first pad until one is), or the keyboard with none: a second pad, or a pad the system lists first that
// nobody holds, never leaves the player's without the menu. Capabilities::gameplayDeviceChoice is off: the battle's
// device is the game's own.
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
			if (pad.physical || pad.directions) pressedSlot_ = slot;
			devices.push_back(device);
		}
		devices.push_back(Keyboard());
		return devices;
	}
	void ScanKeyboard(std::vector<input::Device>&) override {}
	input::Device MenuDevice(const std::vector<input::Device>& devices) override
	{
		const input::Device* first = nullptr;
		for (const input::Device& device : devices) {
			if (device.type != input::PadXInput || !device.connected) continue;
			if (device.index == pressedSlot_) return device;
			if (!first) first = &device;
		}
		return first ? *first : Keyboard();
	}
	void LogInventory(const std::vector<input::Device>& devices) override
	{
		const std::size_t count = devices.size() - 1; // the keyboard is always listed
		if (count == loggedPads_) return;
		loggedPads_ = count;
		sfxt::Log("ember: %zu pad(s) connected", count);
	}
	bool AssignToSide(const input::Device& device, int, bool) override { return device.connected; }
	void ReleaseFromSide(int) override {}
	bool ReadAssignedInput(const input::Device&, int, unsigned& mapped, unsigned& raw) override
	{
		mapped = raw = 0;
		return false;
	}
	// A pad's menu buttons; the keyboard's reach Ember's menu as key messages.
	bool ReadController(int deviceType, int deviceIndex, unsigned& held, unsigned* physical) override
	{
		const pads::Pad pad = deviceType == input::PadXInput ? pads::Read(deviceIndex) : pads::Pad{};
		held = pad.directions;
		if (physical) *physical = pad.physical;
		return pad.connected;
	}
	input::MenuButtons MenuButtons(int, int) override { return {}; }
	std::vector<sf4e::gamepads::NativeController> NativeControllers() override { return {}; }
	bool MenuTakesPads() override { return ShellTakesPads(); }
	sf4e::Gamepads::LayerFrame ReadPadLayer() override { return {}; }
	std::optional<sf4e::gamepads::Identity> PadInSlot(int) override { return std::nullopt; }
	sf4e::gamepads::PromptBrand BrandForDevice(int, int) override { return {}; }
	void SetLayouts(std::vector<sf4e::gamepads::StoredLayout>) override {}
	void SetupPrompt(const sf4e::gamepads::Identity&) override {}
	void BeginSetup(const sf4e::gamepads::Identity&, unsigned) override {}
	void ControlSetup(sf4e::gamepads::SetupCommand, int) override {}
	std::optional<std::string> SaveSetup() override { return std::nullopt; }

private:
	std::size_t loggedPads_ = ~std::size_t{0};
	int pressedSlot_ = -1; // the XInput slot pressed last, -1 before any
};

// The settings go to the library's settings store beside the sidecar (ProductIdentity::settingsBesideModule), as SFV
// Ember's writer does. A test copy (SFXT_NAME, the two-copy rig) keeps its own name out of them.
class SfxtPreferences final : public Preferences {
public:
	Device SavedGameplayDevice() override { return {input::PadXInput, 0, std::nullopt}; }
	std::optional<sf4e::gamepads::Identity> SavedDeviceIdentity() override { return std::nullopt; }
	bool SaveGameplayDevice(int, int, const std::optional<sf4e::gamepads::Identity>&) override { return false; }
	bool Save(const sf4e::netplay::PlayerPreferences& preferences) override { return Queue(preferences) != 0; }
	std::uint64_t Queue(const sf4e::netplay::PlayerPreferences& preferences) override
	{
		if (stopped_ || !preferences.Valid()) return 0;
		if (!writer_) writer_ = std::make_unique<sf4e::netplay::SettingsWriter>(sf4e::netplay::SettingsStore::DefaultDirectory());
		nlohmann::json values = sf4e::netplay::PlayerPreferencesJson(preferences);
		if (GetEnvironmentVariableW(L"SFXT_NAME", nullptr, 0)) values.erase("displayName");
		return writer_->QueueLauncher(std::move(values));
	}
	bool Saved(std::uint64_t revision) override { return writer_ && revision && writer_->SavedLauncherRevision() >= revision; }
	bool Pending() override { return writer_ && writer_->GetStatus().pending; }
	std::string Error() override { return writer_ ? writer_->GetStatus().error : std::string(); }
	void Stop()
	{
		stopped_ = true;
		if (!writer_) return;
		writer_->Stop();
		if (writer_->GetStatus().pending) sfxt::Log("ember: the settings could not be saved before exit: %s", Error().c_str());
	}

private:
	std::unique_ptr<sf4e::netplay::SettingsWriter> writer_;
	bool stopped_ = false;
};

// No Steam (the community build has none), no away sound, no custom content, no self-test.
class SfxtServices final : public Services {
public:
	sf4e::SteamId LocalSteamId() override { return {}; }
	bool SteamOverlayAvailable() override { return false; }
	bool OpenSteamProfile(const sf4e::SteamId&) override { return false; }
	std::vector<std::uint8_t> SteamSessionTicket() override { return {}; }
	void AnnounceAway(bool, int, const char*) override {}
	sf4e::selection::InstalledContentPtr InstalledContent() override
	{
		return std::make_shared<const sf4e::selection::InstalledContent>();
	}
	unsigned long long LogLinesDropped() override { return 0; }
	bool SelfTestRunning() override { return false; }
	void SelfTestTick(bool, const std::string&) override {}
	void SelfTestInput(int, unsigned&, unsigned&) override {}
};

// Of Settings' game rows, only Help's "F10 or Start" hint: SFxT Ember has none of Ember's input and display fixes, pad
// layer, keyboard device, challenger call or pictures yet.
Capabilities SfxtCapabilities()
{
	Capabilities caps;
	caps.settingsFeatures.shortcutHint = true;
	return caps;
}

// Auto delay's bands: SFV's to start with (PORT_DESIGN.md Q4), until SFxT's rollbacks are measured.
constexpr sf4e::InputDelayBands kSfxtDelayBands = {100, 33};

SfxtGameState s_state;
SfxtBattle s_battle;
SfxtInput s_input;
SfxtPreferences s_preferences;
SfxtServices s_services;
NoTraining s_training;
NoReplays s_replays;
NoThemes s_themes;
NoMusic s_music;
const Adapter s_game = {SfxtCapabilities(), kSfxtDelayBands, s_state, s_battle, s_input, s_preferences, s_services, s_training,
	s_replays, s_themes, s_music};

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
		const std::string parts = std::string(sfxt::g_build->name) + "|" + *data + "|" + roster::Fingerprint();
		char hash[17];
		std::snprintf(hash, sizeof hash, "%016llx", static_cast<unsigned long long>(Hash(parts)));
		id = std::string("sfxt/") + SFXT_EMBER_VERSION + "/" + hash;
		sfxt::Log("ember: build id %s (exe %s, game data %s, roster %s)", id.c_str(), sfxt::g_build->name, data->c_str(),
			roster::Fingerprint());
		ready.store(true, std::memory_order_release);
	});
	return &id;
}

void StopPreferences()
{
	s_preferences.Stop();
}

} // namespace sfxte

namespace ember::game {
const Adapter& Game() { return sfxte::s_game; }
} // namespace ember::game
