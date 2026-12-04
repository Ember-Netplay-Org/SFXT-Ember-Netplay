// BattleAddresses (src/game/BattleAddresses.hxx): build detection on fake PE headers, and the table's own consistency.
// What the table says about the real exes is tools/check_addresses.py's to prove.

#include "game/BattleAddresses.hxx"

#include <string>
#include <variant>

#include "FakeImage.hxx"
#include "test_support.hxx"

using namespace sfxt::game;
using sfxt_test::FakeImage;

namespace {

constexpr DWORD kSteamLinkTime = 0x515E967B;
constexpr DWORD kCommunityLinkTime = 0x515E88D7;

// The exe's System::Update as the sidecar's DetectBuild (src/sfxt/Build.cxx) finds it.
void PutUpdatePrologue(FakeImage& image, ExeBuild build) {
	const Code& update = BattleAddressesFor(build)->system.update;
	for (std::size_t i = 0; i < update.prologue.size(); ++i) {
		*Resolve(update.va + i, image.At(0)) = update.prologue[i] < 0 ? 0xAA : static_cast<std::uint8_t>(update.prologue[i]);
	}
}

ExeBuild Detected(const FakeImage& image) {
	const DetectResult result = Detect(image.At(0));
	CHECK(std::holds_alternative<ExeBuild>(result));
	return std::get<ExeBuild>(result);
}
DetectError Refused(const FakeImage& image) {
	const DetectResult result = Detect(image.At(0));
	CHECK(std::holds_alternative<DetectError>(result));
	return std::get<DetectError>(result);
}

void DetectsEachBuildByLinkTimeAndPrologue() {
	FakeImage steam(kSteamLinkTime);
	PutUpdatePrologue(steam, ExeBuild::Steam);
	CHECK(Detected(steam) == ExeBuild::Steam);
	FakeImage community(kCommunityLinkTime);
	PutUpdatePrologue(community, ExeBuild::Community);
	CHECK(Detected(community) == ExeBuild::Community);
}

void AKnownLinkTimeWithoutItsCodeIsPacked() {
	FakeImage steam(kSteamLinkTime); // SteamStub: the code is encrypted until the game runs (here: zeroes)
	CHECK(Refused(steam) == DetectError::Packed);
	PutUpdatePrologue(steam, ExeBuild::Steam);
	*Resolve(BattleAddressesFor(ExeBuild::Steam)->system.update.va + 3, steam.At(0)) ^= 0xFF; // one byte off
	CHECK(Refused(steam) == DetectError::Packed);
}

void AnImageTooSmallForTheCodeIsPacked() {
	FakeImage tiny(kSteamLinkTime, 0x2000);
	CHECK(Refused(tiny) == DetectError::Packed);
}

void AnotherBuildOrNoImageIsRefusedByName() {
	FakeImage other(0x12345678);
	PutUpdatePrologue(other, ExeBuild::Steam);
	CHECK(Refused(other) == DetectError::UnknownBuild);
	FakeImage noDos(kSteamLinkTime);
	reinterpret_cast<IMAGE_DOS_HEADER*>(noDos.At(0))->e_magic = 0;
	CHECK(Refused(noDos) == DetectError::NotAnImage);
	FakeImage noNt(kSteamLinkTime);
	noNt.Nt()->Signature = 0;
	CHECK(Refused(noNt) == DetectError::NotAnImage);
	CHECK(std::string(Describe(DetectError::Packed)).find("packed") != std::string::npos);
}

bool InMementoTable(const BattleAddresses& a, Vtable v) {
	for (std::size_t i = 0; i < a.objects.mementoCount; ++i) {
		if (a.objects.mementos[i].vftable == v.va) return true;
	}
	return false;
}

// The two sources of an object's vftable (the table's row, and the generated memento table) must agree.
void TheVftablesAgreeWithTheMementoTable() {
	for (ExeBuild build : {ExeBuild::Steam, ExeBuild::Community}) {
		const BattleAddresses& a = *BattleAddressesFor(build);
		CHECK_EQ(a.objects.mementoCount, std::size_t(52));
		for (Vtable v : {a.objects.timeDirector, a.objects.matchDirector, a.objects.replayDirector, a.objects.rankDirector,
		                 a.objects.trainingDirector, a.objects.viewDirector, a.objects.blackOutDirector, a.objects.charaActor,
		                 a.objects.projectileActor, a.input.detailDirector}) {
			CHECK(v.Present());
			CHECK(InMementoTable(a, v));
		}
		CHECK(!InMementoTable(a, a.objects.soundActor)); // the sound Actor records nothing
		CHECK(a.flow.fightScene.Present() && !InMementoTable(a, a.flow.fightScene)); // a scene, not a memento class
	}
}

// E9's SEED rows: the two memento classes whose constructors embed an EmRandom, in both builds at the same offsets.
void TheSeedRowsAreMementoClasses() {
	for (ExeBuild build : {ExeBuild::Steam, ExeBuild::Community}) {
		const BattleAddresses& a = *BattleAddressesFor(build);
		const auto seeds = a.seeds.All();
		CHECK_EQ(seeds.size(), std::size_t(2));
		CHECK(seeds[0].vtable.va == a.objects.charaActor.va && seeds[0].at == 0x1C28u && seeds[0].Seed() == 0x1C2Cu);
		CHECK(seeds[1].vtable.va == a.objects.aiActor.va && seeds[1].at == 0x210u);
		for (const EmbeddedRandom& row : seeds) CHECK(InMementoTable(a, row.vtable));
	}
}

void TheRowsHoldWhatTheDocumentsSay() {
	const BattleAddresses& steam = *BattleAddressesFor(ExeBuild::Steam);
	const BattleAddresses& community = *BattleAddressesFor(ExeBuild::Community);
	CHECK_EQ(steam.system.update.va, std::uintptr_t(0x831140));
	CHECK_EQ(community.system.update.va, std::uintptr_t(0x82BF50));
	CHECK_EQ(community.system.destructor.va, std::uintptr_t(0x4E7210));
	CHECK_EQ(community.rng.emRandomSingleton.va, std::uintptr_t(0x132B76C));
	CHECK(community.components.voiceComponent.Present());
	CHECK(!steam.components.voiceComponent.Present()); // not found in the Steam file: absent, not guessed
	CHECK(steam.system.update.prologue.size() >= 9);
	CHECK_EQ(int(steam.system.update.prologue[0]), 0x55);
	CHECK_EQ(std::string(Name(ExeBuild::Community)), std::string("Community"));
}

} // namespace

int main() {
	DetectsEachBuildByLinkTimeAndPrologue();
	AKnownLinkTimeWithoutItsCodeIsPacked();
	AnImageTooSmallForTheCodeIsPacked();
	AnotherBuildOrNoImageIsRefusedByName();
	TheVftablesAgreeWithTheMementoTable();
	TheSeedRowsAreMementoClasses();
	TheRowsHoldWhatTheDocumentsSay();
	std::puts("battle_addresses_test: ok");
	return 0;
}
