// The game's display mode under Borderless (src/game/DisplayMode.hxx) over two fake app functions in synthetic executable
// memory, hooked as the game's are: the display update sees the request DisplayPolicy holds, the words change only when
// the request does, and the config save writes the player's own full screen and leaves the mode's word as it was.

#include "game/DisplayMode.hxx"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "FakeImage.hxx"
#include "test_support.hxx"

using namespace sfxt::game;
using sfxt_test::ExecMemory;

namespace {

constexpr std::uint32_t kFullScreen = 0x110, kPending = 0x124; // the app object's words, as both builds' tables say
constexpr std::size_t kUpdateAt = 0x100, kSaveAt = 0x200;

// stdcall int update(app): what it read at its entry, the full-screen word plus the pending flag shifted left once.
//   push ebp; mov ebp, esp; mov ecx, [ebp+8]; mov eax, [ecx+110h]; mov edx, [ecx+124h]; shl edx, 1; or eax, edx;
//   pop ebp; ret 4
const short kUpdatePrologue[] = {0x55, 0x8B, 0xEC, 0x8B, 0x4D, 0x08};
// stdcall int save(app): the full screen it writes.   push ebp; mov ebp, esp; mov ecx, [ebp+8]; mov eax, [ecx+110h];
//   pop ebp; ret 4
const short kSavePrologue[] = {0x55, 0x8B, 0xEC, 0x8B, 0x4D, 0x08};

using AppFn = int(__stdcall*)(void* app);

DisplayPolicy* g_policy; // the policy the calls ask, switched by the test
ModeRequest Requested(ModeRequest request) { return g_policy->Hold(request); }
bool Saved(bool modes) { return g_policy->SavedFullScreen(modes); }

struct App {
	std::array<std::uint8_t, 0x200> bytes{};
	std::int32_t Word(std::uint32_t offset) const {
		std::int32_t word = 0;
		std::memcpy(&word, bytes.data() + offset, sizeof word);
		return word;
	}
	void Set(std::int32_t fullScreen, std::int32_t pending) {
		std::memcpy(bytes.data() + kFullScreen, &fullScreen, sizeof fullScreen);
		std::memcpy(bytes.data() + kPending, &pending, sizeof pending);
	}
};

int Call(const ExecMemory& image, std::size_t at, App& app) {
	return reinterpret_cast<AppFn>(image.At(at))(app.bytes.data());
}

void HoldsTheGameOnItsFullScreenPath() {
	ExecMemory image(0x1000);
	image.Put(kUpdateAt, {0x55, 0x8B, 0xEC, 0x8B, 0x4D, 0x08, 0x8B, 0x81, 0x10, 0x01, 0x00, 0x00, 0x8B, 0x91, 0x24, 0x01,
		0x00, 0x00, 0xD1, 0xE2, 0x0B, 0xC2, 0x5D, 0xC2, 0x04, 0x00});
	image.Put(kSaveAt, {0x55, 0x8B, 0xEC, 0x8B, 0x4D, 0x08, 0x8B, 0x81, 0x10, 0x01, 0x00, 0x00, 0x5D, 0xC2, 0x04, 0x00});
	const PortAddresses::Display table{Code{0x400000 + kUpdateAt, kUpdatePrologue}, Code{0x400000 + kSaveAt, kSavePrologue},
		kFullScreen, kPending};
	HookSet hooks;
	AttachDisplayMode(hooks, table, Requested, Saved, image.At(0));
	CHECK(static_cast<bool>(hooks.Commit()));

	// Borderless off: the game's own words, read and written as they are. A full screen of 2 (any value but 0 is full
	// screen to the game) shows that a word nobody needs to change is not rewritten as 1.
	DisplayPolicy off(false);
	g_policy = &off;
	App app;
	app.Set(0, 0);
	CHECK_EQ(Call(image, kUpdateAt, app), 0);
	CHECK_EQ(app.Word(kFullScreen), 0);
	CHECK_EQ(app.Word(kPending), 0);
	CHECK_EQ(Call(image, kSaveAt, app), 0);
	app.Set(2, 0);
	CHECK_EQ(Call(image, kUpdateAt, app), 2);
	CHECK_EQ(Call(image, kSaveAt, app), 2);
	CHECK_EQ(app.Word(kFullScreen), 2);

	// Borderless on, the game set to windowed: its first update goes to full screen, applied there.
	DisplayPolicy on(true);
	g_policy = &on;
	app.Set(0, 0);
	CHECK_EQ(Call(image, kUpdateAt, app), 3);
	CHECK_EQ(app.Word(kFullScreen), 1);
	CHECK_EQ(app.Word(kPending), 1);
	// The game applied it (its apply clears the flag): later frames leave the words alone.
	app.Set(2, 0);
	CHECK_EQ(Call(image, kUpdateAt, app), 2);
	CHECK_EQ(app.Word(kFullScreen), 2);
	CHECK_EQ(app.Word(kPending), 0);
	// Alt+Enter (or the game's full-screen option) asks for a window: still full screen, the game's flag kept.
	app.Set(0, 1);
	CHECK_EQ(Call(image, kUpdateAt, app), 3);
	CHECK_EQ(app.Word(kFullScreen), 1);
	// The config save writes the player's own setting, windowed, and the mode's word is as it was again after it.
	app.Set(2, 0);
	CHECK_EQ(Call(image, kSaveAt, app), 0);
	CHECK_EQ(app.Word(kFullScreen), 2);
}

} // namespace

int main() {
	HoldsTheGameOnItsFullScreenPath();
	std::puts("display_mode_test: ok");
	return 0;
}
