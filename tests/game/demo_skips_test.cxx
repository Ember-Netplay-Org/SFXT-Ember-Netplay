// DemoSkips (src/game/battle/DemoSkips.hxx): the intro's skip answered by the frame GGPO plays instead of this
// machine's pad, and the outro's LK held off on frames GGPO plays, over a fake exe image. No game.

#include "game/battle/DemoSkips.hxx"

#include <cstdint>
#include <cstdio>
#include <string>

#include "FakeImage.hxx"
#include "test_support.hxx"

using namespace sfxt::game;
using sfxt_test::FakeImage;

namespace {

// The game's check, thiscall, no args, reading the int ecx points at and returning it.
void PutStubs(FakeImage& image) {
	for (std::uintptr_t offset = 0x3100; offset <= 0x3600; offset += 0x100)
		image.Put(offset, {0x55, 0x8B, 0xEC, 0x8B, 0x01, 0x5D, 0xC3});
}

const short kCheckPrologue[] = {0x55, 0x8B, 0xEC, 0x8B, 0x01};

BattleAddresses TestTable() {
	BattleAddresses a;
	a.flow.introSkip = Code{kPreferredBase + 0x3100, kCheckPrologue};
	a.flow.outroSkip = Code{kPreferredBase + 0x3200, kCheckPrologue};
	a.flow.floorSkip = Code{kPreferredBase + 0x3300, kCheckPrologue};
	a.flow.roundResultSkip = Code{kPreferredBase + 0x3400, kCheckPrologue};
	a.flow.matchResultSkip = Code{kPreferredBase + 0x3500, kCheckPrologue};
	a.flow.outroStart = Code{kPreferredBase + 0x3600, kCheckPrologue};
	return a;
}

// The game's check at `offset`, with the game's own answer `pressed` behind it.
int Check(FakeImage& image, std::uintptr_t offset, int pressed) {
	int answer = pressed;
	return reinterpret_cast<int(__thiscall*)(void*)>(image.At(offset))(&answer);
}

void OutsideAFrameTheGameAnswers() {
	FakeImage image(0);
	PutStubs(image);
	DemoSkips skips;
	HookSet hooks;
	skips.InstallInto(hooks, TestTable(), image.At(0));
	CHECK(hooks.Commit());

	CHECK_EQ(Check(image, 0x3100, 0), 0);
	CHECK_EQ(Check(image, 0x3100, 1), 1);
	CHECK_EQ(Check(image, 0x3200, 0), 0);
	CHECK_EQ(Check(image, 0x3200, 1), 1);
	CHECK_EQ(Check(image, 0x3300, 0), 0);
	CHECK_EQ(Check(image, 0x3300, 1), 1);
}

void AFrameSkipsTheIntroOnlyWhenDecided() {
	FakeImage image(0);
	PutStubs(image);
	DemoSkips skips;
	HookSet hooks;
	skips.InstallInto(hooks, TestTable(), image.At(0));
	CHECK(hooks.Commit());

	{
		const DemoSkips::FrameScope frame(skips, false);
		CHECK_EQ(Check(image, 0x3100, 0), 0);
		CHECK_EQ(Check(image, 0x3100, 1), 0);
		CHECK_EQ(Check(image, 0x3300, 0), 0);
		CHECK_EQ(Check(image, 0x3300, 1), 0);
	}
	{
		const DemoSkips::FrameScope frame(skips, true);
		CHECK_EQ(Check(image, 0x3100, 0), 1);
		CHECK_EQ(Check(image, 0x3300, 0), 1);
	}
	CHECK_EQ(Check(image, 0x3300, 0), 0);
	CHECK_EQ(Check(image, 0x3300, 1), 1);
	CHECK_EQ(Check(image, 0x3100, 0), 0);
}

void ResultAndOutroNeverTakeALocalSkip() {
	FakeImage image(0);
	PutStubs(image);
	DemoSkips skips;
	HookSet hooks;
	skips.InstallInto(hooks, TestTable(), image.At(0));
	CHECK(hooks.Commit());

	for (const auto offset : {0x3200u, 0x3400u, 0x3500u, 0x3600u}) {
		for (const bool skip : {false, true}) {
			const DemoSkips::FrameScope frame(skips, skip);
			CHECK_EQ(Check(image, offset, 1), 0);
			CHECK_EQ(Check(image, offset, 0), 0);
		}
		CHECK_EQ(Check(image, offset, 1), 1);
	}
}

void ANestedFramePutsBackWhatWasOutside() {
	FakeImage image(0);
	PutStubs(image);
	DemoSkips skips;
	HookSet hooks;
	skips.InstallInto(hooks, TestTable(), image.At(0));
	CHECK(hooks.Commit());

	{
		const DemoSkips::FrameScope outer(skips, false);
		{
			const DemoSkips::FrameScope inner(skips, true);
			CHECK_EQ(Check(image, 0x3100, 0), 1);
			CHECK_EQ(Check(image, 0x3300, 0), 1);
		}
		CHECK_EQ(Check(image, 0x3100, 0), 0);
		CHECK_EQ(Check(image, 0x3300, 0), 0);
		CHECK_EQ(Check(image, 0x3200, 1), 0);
	}
	CHECK_EQ(Check(image, 0x3200, 1), 1);
	CHECK_EQ(Check(image, 0x3300, 1), 1);
}

void AWrongBuildIsRefusedBeforeAnythingIsHooked() {
	FakeImage image(0);
	PutStubs(image);
	image.Put(0x3200, {0x55, 0x8B, 0xEC, 0x90, 0x90}); // not the check's prologue
	DemoSkips skips;
	HookSet hooks;
	skips.InstallInto(hooks, TestTable(), image.At(0));
	const HookResult result = hooks.Commit();
	CHECK(result.status == HookStatus::TargetMismatch);
	CHECK_EQ(result.hook, std::string("flow.outroSkip"));

	{
		const DemoSkips::FrameScope frame(skips, true);
		CHECK_EQ(Check(image, 0x3100, 0), 0); // nothing was hooked
	}
}

void AnAbsentCheckIsLeftAlone() {
	FakeImage image(0);
	PutStubs(image);
	DemoSkips skips;
	HookSet hooks;
	BattleAddresses a;
	a.flow.introSkip = Code{kPreferredBase + 0x3100, kCheckPrologue};
	skips.InstallInto(hooks, a, image.At(0));
	CHECK(hooks.Commit());

	{
		const DemoSkips::FrameScope frame(skips, false);
		CHECK_EQ(Check(image, 0x3100, 1), 0); // installed: a local Start cannot bypass the shared decision
		CHECK_EQ(Check(image, 0x3300, 1), 1); // no floor hook on this build
		CHECK_EQ(Check(image, 0x3200, 1), 1); // the outro check is not hooked: the game answers
	}
	CHECK_EQ(Check(image, 0x3100, 1), 1); // outside a simulated frame the game still answers
}

} // namespace

int main() {
	OutsideAFrameTheGameAnswers();
	AFrameSkipsTheIntroOnlyWhenDecided();
	ResultAndOutroNeverTakeALocalSkip();
	ANestedFramePutsBackWhatWasOutside();
	AWrongBuildIsRefusedBeforeAnythingIsHooked();
	AnAbsentCheckIsLeftAlone();
	std::puts("demo_skips_test: ok");
	return 0;
}
