// BattleDriver (src/game/BattleDriver.hxx) over a fake exe image: an address table of the test's own points the two hooks
// at stub functions, so the detours, the trampoline and the registration are all real while the game is not.

#include "game/BattleDriver.hxx"
#include "game/FramePart.hxx"

#include "FakeImage.hxx"
#include "test_support.hxx"

using namespace sfxt::game;
using sfxt_test::FakeImage;

namespace {

constexpr std::uintptr_t kUpdateVa = kPreferredBase + 0x3000;
constexpr std::uintptr_t kDestructorVa = kPreferredBase + 0x3100;
const short kUpdatePrologue[] = {0x55, 0x8B, 0xEC, 0xB8, 0x07, 0x00, 0x00, 0x00};
const short kDestructorPrologue[] = {0x55, 0x8B, 0xEC, 0x8B, 0xC1};

// System::Update, thiscall(system): returns 7.   Deleting destructor, thiscall(system, flags) ret 4: returns system.
void PutStubs(FakeImage& image) {
	image.Put(0x3000, {0x55, 0x8B, 0xEC, 0xB8, 0x07, 0x00, 0x00, 0x00, 0x5D, 0xC3});
	image.Put(0x3100, {0x55, 0x8B, 0xEC, 0x8B, 0xC1, 0x5D, 0xC2, 0x04, 0x00});
}

BattleAddresses TestTable() {
	BattleAddresses a;
	a.system.update = Code{kUpdateVa, kUpdatePrologue};
	a.system.destructor = Code{kDestructorVa, kDestructorPrologue};
	return a;
}

int CallUpdate(const FakeImage& image, void* system) {
	return reinterpret_cast<int(__thiscall*)(void*)>(image.At(0x3000))(system);
}
void* CallDestructor(const FakeImage& image, void* system) {
	return reinterpret_cast<void*(__thiscall*)(void*, unsigned)>(image.At(0x3100))(system, 1);
}

struct Recorder : BattleDriver {
	int updates = 0;
	void* lastSystem = nullptr;
	void* gone = nullptr;
	int Update(BattleUpdate& update) override {
		CHECK(Frames().part == FramePart::BattleUpdate);
		++updates;
		lastSystem = update.System();
		return 100 + update.RunOriginal() + update.RunOriginal(); // a resim runs the game's update as often as it likes
	}
	void BattleGone(void* system) override { gone = system; }
};

void WithoutADriverTheGamesUpdateRuns() {
	FakeImage image(0);
	PutStubs(image);
	HookSet hooks;
	InstallBattleDriver(hooks, TestTable(), image.At(0));
	CHECK(hooks.Commit());
	int system = 0;
	const long before = Frames().updates;
	CHECK_EQ(CallUpdate(image, &system), 7);
	CHECK_EQ(Frames().updates - before, 1L); // the heartbeat counts the game's own updates too
	CHECK(Frames().part == FramePart::Game && Frames().thread == GetCurrentThreadId());
	CHECK(CallDestructor(image, &system) == &system);
}

void ADriverGetsTheUpdateAndRunsTheOriginalAsOftenAsItWants() {
	FakeImage image(0);
	PutStubs(image);
	HookSet hooks;
	InstallBattleDriver(hooks, TestTable(), image.At(0));
	CHECK(hooks.Commit());
	Recorder driver;
	SetBattleDriver(&driver);
	int system = 0;
	CHECK_EQ(CallUpdate(image, &system), 114); // 100 + 7 + 7
	CHECK_EQ(driver.updates, 1);
	CHECK(driver.lastSystem == &system);
	CHECK_EQ(CallUpdate(image, &system), 114);
	CHECK_EQ(driver.updates, 2);
	SetBattleDriver(nullptr);
	CHECK_EQ(CallUpdate(image, &system), 7); // the game's own again
	CHECK_EQ(driver.updates, 2);
}

void TheDestructorHookReportsTheEndOfTheBattleAfterTheOriginal() {
	FakeImage image(0);
	PutStubs(image);
	HookSet hooks;
	InstallBattleDriver(hooks, TestTable(), image.At(0));
	CHECK(hooks.Commit());
	Recorder driver;
	SetBattleDriver(&driver);
	int system = 0;
	CHECK(CallDestructor(image, &system) == &system); // the original's result passes through
	CHECK(driver.gone == &system);
	SetBattleDriver(nullptr);
	driver.gone = nullptr;
	CHECK(CallDestructor(image, &system) == &system);
	CHECK(driver.gone == nullptr);
}

void AWrongBuildIsRefusedBeforeAnythingIsHooked() {
	FakeImage image(0);
	PutStubs(image);
	image.Put(0x3100, {0x55, 0x8B, 0xEC, 0x90, 0x90}); // not the destructor's prologue
	HookSet hooks;
	InstallBattleDriver(hooks, TestTable(), image.At(0));
	const HookResult result = hooks.Commit();
	CHECK(result.status == HookStatus::TargetMismatch);
	CHECK_EQ(result.hook, std::string("system.destructor"));
	CHECK_EQ(CallUpdate(image, nullptr), 7);
	Recorder driver;
	SetBattleDriver(&driver);
	CHECK_EQ(CallUpdate(image, nullptr), 7); // the update was not hooked either
	CHECK_EQ(driver.updates, 0);
	SetBattleDriver(nullptr);
}

} // namespace

int main() {
	WithoutADriverTheGamesUpdateRuns();
	ADriverGetsTheUpdateAndRunsTheOriginalAsOftenAsItWants();
	TheDestructorHookReportsTheEndOfTheBattleAfterTheOriginal();
	AWrongBuildIsRefusedBeforeAnythingIsHooked();
	std::puts("battle_driver_test: ok");
	return 0;
}
