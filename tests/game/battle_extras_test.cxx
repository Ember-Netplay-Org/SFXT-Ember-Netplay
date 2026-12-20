// BattleExtras (src/game/battle/BattleExtras.hxx) over a synthetic battle: every region of the gap list saved and written
// back, the fighter tail's and the motion block's live words left live, projectiles and seed holders that leave the maps
// between the save and the load, seeds only where the SEED rows say and only while their EmRandom is there, the slot's room, the replay recorder's idle check,
// and no allocation on the save and load path once bound.

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <new>

#include "FakeBattle.hxx"
#include "game/battle/BattleExtras.hxx"

using namespace sfxt_test;

namespace {

std::size_t g_allocations = 0;

} // namespace

void* operator new(std::size_t size) {
	++g_allocations;
	if (void* p = std::malloc(size ? size : 1)) return p;
	throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

namespace {

using Object = FakeObject<0x200>;
using Fighter = FakeObject<0x4000>;

struct Engine final : EngineCalls {
	std::uint8_t* actions[2] = {};
	std::uint8_t* voices[2] = {};
	void* fighters[2] = {};
	std::uint8_t* timeState = nullptr;
	std::uint8_t* recorder = nullptr;
	std::uint8_t* ActionComponent(void* f) override { return f == fighters[0] ? actions[0] : f == fighters[1] ? actions[1] : nullptr; }
	std::uint8_t* VoiceComponent(void* f) override { return f == fighters[0] ? voices[0] : f == fighters[1] ? voices[1] : nullptr; }
	std::uint8_t* TimeState(void*) override { return timeState; }
	std::uint8_t* ReplayRecorder() override { return recorder; }
	void ExitScene(std::uint8_t*) override {}
	void EnterScene(std::uint8_t*) override {}
};

// A class of the address table's SEED rows: an embedded EmRandom (vftable word, then the seed) at +0x20. Another
// EmRandom vftable at +0x80 that no row lists (heap leftovers past an object, or a class the table misses) is never a seed.
constexpr std::uint32_t kEmRandomAt = 0x20;
constexpr std::size_t kSeed = kEmRandomAt + 4, kUnlisted = 0x84;

struct Battle {
	FakeVtables image;
	BattleAddresses a;
	FakeSystem system;
	FakeInput input;
	Object match, time, seedHolder;
	FakeObject<0x600> timeState;
	FakeObject<0x304 * 2> teams;
	Fighter fighter[2];
	FakeObject<0x1000> action[2];
	Object voice[2], recorder;
	std::vector<std::unique_ptr<Object>> projectiles;
	Engine engine;
	std::uint32_t emRandom = 0;

	Battle() {
		a.input.director = FakeInput::MakeVtable(image);
		a.objects.matchDirector = image.Add({nullptr});
		a.objects.timeDirector = image.Add({nullptr});
		a.objects.charaActor = image.Add({nullptr});
		a.objects.projectileActor = image.Add({nullptr});
		a.rng.emRandom = image.Add({nullptr});
		const Vtable holder = image.Add({nullptr});
		a.seeds.Add(holder, kEmRandomAt);
		emRandom = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(Resolve(a.rng.emRandom.va, image.Image())));

		input.outer.SetVtable(a.input.director, image);
		match.SetVtable(a.objects.matchDirector, image);
		time.SetVtable(a.objects.timeDirector, image);
		seedHolder.SetVtable(holder, image);
		seedHolder.Set(kSeed - 4, emRandom);
		seedHolder.Set(kUnlisted - 4, emRandom);
		timeState.Set(0x74, teams.Ptr());
		timeState.Set(0x78, teams.bytes.data() + teams.bytes.size());
		for (int i = 0; i < 2; ++i) {
			fighter[i].SetVtable(a.objects.charaActor, image);
			engine.fighters[i] = fighter[i].Ptr();
			engine.actions[i] = action[i].bytes.data();
			engine.voices[i] = voice[i].bytes.data();
		}
		engine.timeState = timeState.bytes.data();
		AddProjectiles(2);
	}
	void AddProjectiles(int n) {
		while (n-- > 0) {
			projectiles.push_back(std::make_unique<Object>());
			projectiles.back()->SetVtable(a.objects.projectileActor, image);
		}
		Reseat();
	}
	void Reseat() {
		std::vector<void*> actors = {fighter[0].Ptr(), fighter[1].Ptr(), seedHolder.Ptr()};
		for (auto& p : projectiles) actors.push_back(p->Ptr());
		system.actors.Set(actors);
		system.directors.Set({input.outer.Ptr(), match.Ptr(), time.Ptr()});
	}
	BattleSystem View() { return system.View(a, image); }
};

// Without a motion track the game reads the model back as-is. E2 must put back the saved map before using it.
void RestoredPoseReplacesFutureModelBones() {
	auto b = std::make_unique<Battle>();
	Object visual, model;
	std::array<std::array<float, 16>, 4> matrices{}; // three bones plus a guard
	std::array<void*, 2> components{visual.Ptr(), nullptr};
	b->a.objects.charaVisual = b->image.Add({nullptr});
	visual.SetVtable(b->a.objects.charaVisual, b->image);
	b->fighter[0].Set(0x38, components.data());
	b->fighter[0].Set(0x3C, components.data() + 2);
	visual.Set(0x14, model.Ptr());
	model.Set(0x30, matrices.data());
	model.Set<std::uint32_t>(0x44, 3);
	for (std::size_t i = 0; i < 40; ++i) b->fighter[0].Set<std::uint32_t>(0x1C70 + i * 4, 0xFFFFFFFF);
	b->fighter[0].Set<std::uint32_t>(0x1C70, 2);          // the first bone maps to bone 2
	b->fighter[0].Set<std::uint32_t>(0x1C70 + 4, 3);      // index 3: past the model's three bones
	b->fighter[0].Set<std::uint32_t>(0x1C70 + 39 * 4, 0); // the last bone maps to bone 0

	BattleExtras extras(b->engine);
	BattleSystem s = b->View();
	CHECK(extras.Bind(s, 1) == ExtrasBind::Bound);
	CHECK(extras.Save(0, s) == ExtrasSave::Saved);

	// After the save the game re-maps the bones and the model holds a later pose.
	b->fighter[0].Set<std::uint32_t>(0x1C70, 1);
	b->fighter[0].Set<std::uint32_t>(0x1C70 + 4, 2);
	b->fighter[0].Set<std::uint32_t>(0x1C70 + 39 * 4, 1);
	matrices[0][12] = 0.9f;
	matrices[1][12] = 0.1f;
	matrices[2][12] = 0.3072163f;
	matrices[3][12] = 0.2f;

	// The native memento has restored the actor's old pose by now.
	b->fighter[0].Set<float>(0x180 + 0x30, -0.332855f);
	b->fighter[0].Set<float>(0x180 + 39 * 64 + 0x30, 0.6154f);

	CHECK(extras.Restore(0, s).saved);
	CHECK_EQ(matrices[2][12], -0.332855f);
	CHECK_EQ(matrices[0][12], 0.6154f);
	CHECK_EQ(matrices[1][12], 0.1f); // unmapped
	CHECK_EQ(matrices[3][12], 0.2f); // out of range
}

void EveryRegionComesBack() {
	auto b = std::make_unique<Battle>();
	BattleExtras extras(b->engine);
	BattleSystem s = b->View();
	CHECK(extras.Bind(s, 3) == ExtrasBind::Bound);
	CHECK(extras.InputDetail() == b->input.detail.bytes.data());
	b->input.SetClock(41);
	b->match.Set<std::uint32_t>(0x1E4, 0x1234);
	b->system.control.Set<std::uint32_t>(0x14, 0x10);
	b->system.control.Set<std::uint32_t>(0x34, 1); // slow motion: counter 1 of divider 3
	b->system.control.Set<std::uint32_t>(0x38, 3);
	b->system.control.Set<std::uint32_t>(0x10, 1);   // word [4]: a round restart requested
	b->system.control.Set<std::uint32_t>(0x1C, 7);   // word [7]: DirectorMediator slot 21's
	b->system.control.Set<std::uint32_t>(0x30, 1);   // word [12]: the draw skip
	b->system.control.Set<std::uint32_t>(0x3C, 0x4); // word [15]: the slow motion's flags
	b->timeState.Set<std::uint32_t>(0x200, 2);
	b->teams.Set<std::uint32_t>(0x304 + 0x50, 1); // team 2's rounds won
	b->fighter[1].Set<std::uint32_t>(0x2000, 0xF1);
	b->fighter[0].Set<std::uint32_t>(0x70, 5);
	b->action[0].Set<std::uint32_t>(0x600, 0xAC);
	b->voice[1].Set<std::uint32_t>(0x174, 3);
	b->projectiles[1]->Set<std::uint32_t>(0x78, 1);
	b->seedHolder.Set<std::uint32_t>(kSeed, 0x5EED);
	b->seedHolder.Set<std::uint32_t>(kUnlisted, 0x11);
	CHECK(extras.Save(1, s) == ExtrasSave::Saved);

	b->input.SetClock(99);
	b->match.Set<std::uint32_t>(0x1E4, 0);
	b->system.control.Set<std::uint32_t>(0x14, 0);
	b->system.control.Set<std::uint32_t>(0x34, 0);
	b->system.control.Set<std::uint32_t>(0x38, 0);
	b->system.control.Set<std::uint32_t>(0x10, 0);
	b->system.control.Set<std::uint32_t>(0x1C, 0);
	b->system.control.Set<std::uint32_t>(0x30, 0);
	b->system.control.Set<std::uint32_t>(0x3C, 0);
	b->system.control.Set<std::uint32_t>(0x40, 0xBAD); // past the update control's region: the restore leaves it
	b->timeState.Set<std::uint32_t>(0x200, 3);
	b->teams.Set<std::uint32_t>(0x304 + 0x50, 2);
	b->fighter[1].Set<std::uint32_t>(0x2000, 0);
	b->fighter[0].Set<std::uint32_t>(0x70, 9);
	b->action[0].Set<std::uint32_t>(0x600, 0);
	b->voice[1].Set<std::uint32_t>(0x174, 0);
	b->projectiles[1]->Set<std::uint32_t>(0x78, 0);
	b->seedHolder.Set<std::uint32_t>(kSeed, 0);
	b->seedHolder.Set<std::uint32_t>(kUnlisted, 0x22);
	b->fighter[0].Set<std::uint32_t>(0x50, 0xBAD); // outside every region: the restore leaves it

	const ExtrasRestore r = extras.Restore(1, s);
	CHECK(r.saved);
	CHECK_EQ(r.ownersGone, 0);
	CHECK_EQ(r.seedsMoved, 0);
	CHECK_EQ(b->input.Clock(), 41);
	CHECK_EQ(b->match.Get<std::uint32_t>(0x1E4), 0x1234u);
	CHECK_EQ(b->system.control.Get<std::uint32_t>(0x14), 0x10u);
	CHECK_EQ(b->system.control.Get<std::uint32_t>(0x34), 1u);
	CHECK_EQ(b->system.control.Get<std::uint32_t>(0x38), 3u);
	CHECK_EQ(b->system.control.Get<std::uint32_t>(0x10), 1u);
	CHECK_EQ(b->system.control.Get<std::uint32_t>(0x1C), 7u);
	CHECK_EQ(b->system.control.Get<std::uint32_t>(0x30), 1u);
	CHECK_EQ(b->system.control.Get<std::uint32_t>(0x3C), 0x4u);
	CHECK_EQ(b->system.control.Get<std::uint32_t>(0x40), 0xBADu);
	CHECK_EQ(b->timeState.Get<std::uint32_t>(0x200), 2u);
	CHECK_EQ(b->teams.Get<std::uint32_t>(0x304 + 0x50), 1u);
	CHECK_EQ(b->fighter[1].Get<std::uint32_t>(0x2000), 0xF1u);
	CHECK_EQ(b->fighter[0].Get<std::uint32_t>(0x70), 5u);
	CHECK_EQ(b->action[0].Get<std::uint32_t>(0x600), 0xACu);
	CHECK_EQ(b->voice[1].Get<std::uint32_t>(0x174), 3u);
	CHECK_EQ(b->projectiles[1]->Get<std::uint32_t>(0x78), 1u);
	CHECK_EQ(b->seedHolder.Get<std::uint32_t>(kSeed), 0x5EEDu);
	CHECK_EQ(b->seedHolder.Get<std::uint32_t>(kUnlisted), 0x22u); // no row lists it: not a seed
	CHECK_EQ(b->fighter[0].Get<std::uint32_t>(0x50), 0xBADu);

	// 1 input window, 1 update control, 1 latch, 4 time state ranges, 2 teams, per fighter tail + timers + motion + voice,
	// 2 projectiles' timers, 1 seed.
	CHECK_EQ(extras.Saved(1).size(), std::size_t(1 + 1 + 1 + 4 + 2 + 2 * 4 + 2 + 1));
	CHECK_EQ(r.regions, 20);
	const auto saved = extras.Saved(1);
	const auto seed = std::find_if(saved.begin(), saved.end(), [](const ExtraRegion& r) { return r.kind == RegionKind::EmbeddedSeed; });
	CHECK(seed != saved.end() && seed->owner == b->seedHolder.Ptr());
	CHECK_EQ(extras.SavedBytes(1, *seed).size(), std::size_t(4));
	CHECK_EQ(extras.SavedBytes(1, *seed)[0], std::uint8_t(0xED));
	CHECK(extras.Saved(0).empty()); // never saved
	CHECK(!extras.Restore(0, s).saved);
}

// Pointer-holding words survive a restore as they are live: the fighter tail's hit vector (FighterTail.hxx) and the
// motion block's Action shared_ptr (block +0x8B4, kMotionAction). Putting older ones back freed buffers twice (bb4f622c, the Deck's R6025).
void LiveWordsStayLive() {
	auto b = std::make_unique<Battle>();
	BattleExtras extras(b->engine);
	BattleSystem s = b->View();
	CHECK(extras.Bind(s, 1) == ExtrasBind::Bound);
	b->fighter[0].Set<std::uint32_t>(0x3698, 0x1000); // hit vector {begin, end, capacity}
	b->fighter[0].Set<std::uint32_t>(0x36A0, 0x1078);
	b->fighter[0].Set<std::uint32_t>(0x3600, 7);      // a plain tail word
	b->action[1].Set<std::uint32_t>(kMotionAction, 0xA0);     // the current Action
	b->action[1].Set<std::uint32_t>(0x8C0, 1);
	CHECK(extras.Save(0, s) == ExtrasSave::Saved);
	b->fighter[0].Set<std::uint32_t>(0x3698, 0x2000); // grown: a new buffer
	b->fighter[0].Set<std::uint32_t>(0x36A0, 0x20F0);
	b->fighter[0].Set<std::uint32_t>(0x3600, 8);
	b->action[1].Set<std::uint32_t>(kMotionAction, 0xB0);
	b->action[1].Set<std::uint32_t>(0x8C0, 2);
	const ExtrasRestore r = extras.Restore(0, s);
	CHECK_EQ(r.liveWordsKept, 1);
	CHECK_EQ(b->fighter[0].Get<std::uint32_t>(0x3698), 0x2000u);
	CHECK_EQ(b->fighter[0].Get<std::uint32_t>(0x36A0), 0x20F0u);
	CHECK_EQ(b->fighter[0].Get<std::uint32_t>(0x3600), 7u);
	CHECK_EQ(b->action[1].Get<std::uint32_t>(kMotionAction), 0xB0u);
	CHECK_EQ(b->action[1].Get<std::uint32_t>(0x8C0), 1u);
}

// A projectile that died after the save (its block maybe reused) and a seed holder replaced by another object at the same
// address are skipped and counted; a projectile born after the save is not touched.
void OwnersThatLeftAreSkipped() {
	auto b = std::make_unique<Battle>();
	BattleExtras extras(b->engine);
	BattleSystem s = b->View();
	CHECK(extras.Bind(s, 1) == ExtrasBind::Bound);
	b->projectiles[0]->Set<std::uint32_t>(0x70, 3);
	CHECK(extras.Save(0, s) == ExtrasSave::Saved);
	b->projectiles[0]->Set<std::uint32_t>(0x70, 0x77);
	// Both die (their memory kept here, so the new one cannot take an old address: a reused address with the same
	// vftable is taken for the same projectile, as the sidecar's address-keyed rings did).
	auto gone = std::move(b->projectiles[0]);
	auto other = std::move(b->projectiles[1]);
	b->projectiles.clear();
	b->AddProjectiles(1); // a new one
	b->projectiles[0]->Set<std::uint32_t>(0x70, 0x55);
	b->seedHolder.SetVtable(b->a.objects.timeDirector, b->image); // another class now lives at the holder's address
	const ExtrasRestore r = extras.Restore(0, s);
	CHECK_EQ(r.ownersGone, 3);
	CHECK_EQ(other->Get<std::uint32_t>(0x70), 0u);
	CHECK_EQ(gone->Get<std::uint32_t>(0x70), 0x77u);
	CHECK_EQ(b->projectiles[0]->Get<std::uint32_t>(0x70), 0x55u);
}

// E12: the battle camera's own state and its three EmCameras come back (a replay steps the camera from where the saved
// frame had it); the current-camera shared_ptr at +0x6C and every EmCamera's vftable stay live; Camera regions are their
// own kind (hashed in one process only). A battle without a camera binds without them.
void TheCameraComesBack() {
	auto b = std::make_unique<Battle>();
	FakeObject<0x140> camera;
	std::array<FakeObject<0xE0>, 3> em{};
	b->a.objects.cameraActor = b->image.Add({nullptr});
	camera.SetVtable(b->a.objects.cameraActor, b->image);
	for (std::size_t i = 0; i < em.size(); ++i) camera.Set(0x54 + 8 * i, em[i].Ptr());
	b->system.actors.Set({b->fighter[0].Ptr(), b->fighter[1].Ptr(), camera.Ptr()});
	BattleExtras extras(b->engine);
	BattleSystem s = b->View();
	CHECK(extras.Bind(s, 1) == ExtrasBind::Bound);
	camera.Set<float>(0x78, 1.0f);
	camera.Set<std::uint32_t>(0x6C, 0xC0);
	em[1].Set<float>(0x90, 2.5f); // the position
	em[2].Set<std::uint32_t>(0, 0x1234);
	camera.Set<std::uint32_t>(0x88, 0x11); // words the constructors never write: heap leftovers, left live
	em[0].Set<std::uint32_t>(0x8, 0x22);
	CHECK(extras.Save(0, s) == ExtrasSave::Saved);
	camera.Set<std::uint32_t>(0x88, 0x33);
	em[0].Set<std::uint32_t>(0x8, 0x44);
	camera.Set<float>(0x78, 0.5f);
	camera.Set<std::uint32_t>(0x6C, 0xD0);
	em[1].Set<float>(0x90, 3.0f);
	em[2].Set<std::uint32_t>(0, 0x5678);
	CHECK(extras.Restore(0, s).saved);
	CHECK_EQ(camera.Get<float>(0x78), 1.0f);
	CHECK_EQ(em[1].Get<float>(0x90), 2.5f);
	CHECK_EQ(camera.Get<std::uint32_t>(0x6C), 0xD0u);
	CHECK_EQ(em[2].Get<std::uint32_t>(0), 0x5678u);
	CHECK_EQ(camera.Get<std::uint32_t>(0x88), 0x33u);
	CHECK_EQ(em[0].Get<std::uint32_t>(0x8), 0x44u);
	const auto saved = extras.Saved(0);
	const auto count = [&](RegionKind kind) { return std::count_if(saved.begin(), saved.end(), [&](const ExtraRegion& r) { return r.kind == kind; }); };
	const auto isCamera = [](const ExtraRegion& r) {
		return r.kind == RegionKind::Camera || r.kind == RegionKind::CameraAim || r.kind == RegionKind::CameraLens ||
		       r.kind == RegionKind::ShownLens;
	};
	CHECK_EQ(count(RegionKind::Camera), 4);
	CHECK_EQ(count(RegionKind::CameraAim), 1);
	CHECK_EQ(count(RegionKind::CameraLens), 2);
	CHECK_EQ(count(RegionKind::ShownLens), 1);
	CHECK(std::all_of(saved.begin(), saved.end(), [&](const ExtraRegion& r) { return isCamera(r) == (r.part == ExtraPart::Camera); }));
}

// A seed is written back only where the EmRandom vftable still precedes it (RngSeeds.hxx, 653c1889).
void ASeedWithoutItsEmRandomIsLeftAlone() {
	auto b = std::make_unique<Battle>();
	BattleExtras extras(b->engine);
	BattleSystem s = b->View();
	CHECK(extras.Bind(s, 1) == ExtrasBind::Bound);
	b->seedHolder.Set<std::uint32_t>(kSeed, 0x5EED);
	CHECK(extras.Save(0, s) == ExtrasSave::Saved);
	b->seedHolder.Set<std::uint32_t>(kSeed - 4, 0);
	b->seedHolder.Set<std::uint32_t>(kSeed, 0x99);
	CHECK_EQ(extras.Restore(0, s).seedsMoved, 1);
	CHECK_EQ(b->seedHolder.Get<std::uint32_t>(kSeed), 0x99u);
}

void NothingAllocatesOnceBound() {
	auto b = std::make_unique<Battle>();
	BattleExtras extras(b->engine);
	BattleSystem s = b->View();
	CHECK(extras.Bind(s, 10) == ExtrasBind::Bound);
	CHECK(extras.Save(0, s) == ExtrasSave::Saved);
	const std::size_t before = g_allocations;
	for (int frame = 0; frame < 200; ++frame) {
		CHECK(extras.Save(frame % 10, s) == ExtrasSave::Saved);
		CHECK(extras.Restore(frame % 10, s).saved);
	}
	CHECK_EQ(g_allocations, before);
}

void TooManyRegionsFailTheSave() {
	auto b = std::make_unique<Battle>();
	BattleExtras extras(b->engine);
	BattleSystem s = b->View();
	CHECK(extras.Bind(s, 1) == ExtrasBind::Bound);
	b->AddProjectiles(static_cast<int>(BattleExtras::kMaxFoundRegions)); // with the seed, one past the room
	CHECK(extras.Save(0, s) == ExtrasSave::TooManyRegions);
	CHECK(!extras.Restore(0, s).saved);
	CHECK(extras.Saved(0).empty());
}

void BindRefusesWhatItCannotSave() {
	auto b = std::make_unique<Battle>();
	BattleExtras extras(b->engine);
	b->recorder.Set<std::uint32_t>(0x10 + 0x94 * 2 + 0x8C, 1); // slot 2 records
	b->engine.recorder = b->recorder.bytes.data();
	CHECK(extras.Bind(b->View(), 1) == ExtrasBind::ReplayRecording);
	b->recorder.Set<std::uint32_t>(0x10 + 0x94 * 2 + 0x8C, 0);
	CHECK(extras.Bind(b->View(), 1) == ExtrasBind::Bound);
	b->engine.timeState = nullptr;
	CHECK(extras.Bind(b->View(), 1) == ExtrasBind::NoTimeState);
	b->engine.timeState = b->timeState.bytes.data();
	b->engine.actions[1] = nullptr;
	CHECK(extras.Bind(b->View(), 1) == ExtrasBind::NoActionComponent);
	b->engine.actions[1] = b->action[1].bytes.data();
	b->system.directors.Set({b->match.Ptr(), b->time.Ptr()});
	CHECK(extras.Bind(b->View(), 1) == ExtrasBind::NoInputDirector);
	CHECK(extras.InputDetail() == nullptr);
	CHECK(*Describe(ExtrasBind::ReplayRecording) != '\0');
}

// Steam has no voice getter: the battle binds without E8.
void NoVoiceComponentIsNoRegion() {
	auto b = std::make_unique<Battle>();
	b->engine.voices[0] = b->engine.voices[1] = nullptr;
	BattleExtras extras(b->engine);
	BattleSystem s = b->View();
	CHECK(extras.Bind(s, 1) == ExtrasBind::Bound);
	CHECK(extras.Save(0, s) == ExtrasSave::Saved);
	CHECK_EQ(extras.Saved(0).size(), std::size_t(1 + 1 + 1 + 4 + 2 + 2 * 3 + 2 + 1));
}

// A component the way MSVC lays out RTTI: the vftable's word -1 is the complete object locator, its +0xC the type
// descriptor, whose +0x8 is the mangled name.
struct FakeRttiComponent {
	struct Descriptor {
		std::uint32_t vftable = 0, spare = 0;
		char name[80] = {};
	} descriptor;
	std::uint32_t locator[5] = {};
	std::uint32_t vftable[2] = {}; // [0] the locator, [1] the first slot
	FakeObject<0x100> object;
	explicit FakeRttiComponent(const char* mangled) {
		std::snprintf(descriptor.name, sizeof descriptor.name, "%s", mangled);
		locator[3] = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(&descriptor));
		vftable[0] = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(locator));
		object.Set<std::uint32_t>(0, static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(&vftable[1])));
	}
};

// E13: a fighter's UniqueControlComponent keeps the handle of the looping sound it plays at +0x6C (ALS a second at +0x70),
// and its SoundControlComponent its voice slots' sounds at +0xA4..+0xE0, which no memento records; any other component is
// left alone.
void LoopingSoundHandlesComeBack() {
	auto b = std::make_unique<Battle>();
	FakeRttiComponent unique(".?AVUniqueControlComponent@ALS@Detail@Chara@Battle@SFTK@XG@@");
	FakeRttiComponent other(".?AVCommandComponent@Detail@Chara@Battle@SFTK@XG@@");
	FakeRttiComponent slots(".?AVSoundControlComponent@Detail@Chara@Battle@SFTK@XG@@");
	std::array<std::uint32_t, 6> components = {static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(other.object.Ptr())), 0,
	                                           static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(unique.object.Ptr())), 0,
	                                           static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(slots.object.Ptr())), 0};
	b->fighter[0].Set<std::uint32_t>(0x38, static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(components.data())));
	b->fighter[0].Set<std::uint32_t>(0x3C, static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(components.data() + 6)));
	BattleExtras extras(b->engine);
	BattleSystem s = b->View();
	CHECK(extras.Bind(s, 1) == ExtrasBind::Bound);
	unique.object.Set<std::uint32_t>(0x6C, 0x0019FF06); // playing at the save
	other.object.Set<std::uint32_t>(0x6C, 5);
	slots.object.Set<std::uint32_t>(0xA4, 0x0093FF05); // voice slot 1's sound
	CHECK(extras.Save(0, s) == ExtrasSave::Saved);
	slots.object.Set<std::uint32_t>(0xA4, 0x0094FF05); // stopped for a newer one after the frame
	unique.object.Set<std::uint32_t>(0x6C, 0);          // stopped and cleared after the frame
	unique.object.Set<std::uint32_t>(0x70, 0x0020FF05); // the ALS loop started after it
	other.object.Set<std::uint32_t>(0x6C, 6);
	CHECK(extras.Restore(0, s).saved);
	CHECK_EQ(unique.object.Get<std::uint32_t>(0x6C), 0x0019FF06u);
	CHECK_EQ(unique.object.Get<std::uint32_t>(0x70), 0u);
	CHECK_EQ(other.object.Get<std::uint32_t>(0x6C), 6u);
	CHECK_EQ(slots.object.Get<std::uint32_t>(0xA4), 0x0093FF05u);
	const auto saved = extras.Saved(0);
	CHECK_EQ(std::count_if(saved.begin(), saved.end(), [](const ExtraRegion& r) { return r.part == ExtraPart::SoundHolder; }), 3);
}

// A projectile's SoundControlComponent (Projectile::Detail::Actor::vf3 makes one): found again at each save, like the
// projectile itself.
void AProjectilesVoiceSlotsComeBack() {
	auto b = std::make_unique<Battle>();
	FakeRttiComponent slots(".?AVSoundControlComponent@Action@Battle@SFTK@XG@@");
	std::array<std::uint32_t, 2> components = {static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(slots.object.Ptr())), 0};
	Object& projectile = *b->projectiles[0];
	projectile.Set<std::uint32_t>(0x38, static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(components.data())));
	projectile.Set<std::uint32_t>(0x3C, static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(components.data() + 2)));
	BattleExtras extras(b->engine);
	BattleSystem s = b->View();
	CHECK(extras.Bind(s, 1) == ExtrasBind::Bound);
	slots.object.Set<std::uint32_t>(0xA8, 0x0012FF07);
	CHECK(extras.Save(0, s) == ExtrasSave::Saved);
	slots.object.Set<std::uint32_t>(0xA8, 0x0013FF07);
	CHECK(extras.Restore(0, s).saved);
	CHECK_EQ(slots.object.Get<std::uint32_t>(0xA8), 0x0012FF07u);
}

} // namespace

int main() {
	EveryRegionComesBack();
	RestoredPoseReplacesFutureModelBones();
	LiveWordsStayLive();
	OwnersThatLeftAreSkipped();
	TheCameraComesBack();
	ASeedWithoutItsEmRandomIsLeftAlone();
	NothingAllocatesOnceBound();
	TooManyRegionsFailTheSave();
	BindRefusesWhatItCannotSave();
	NoVoiceComponentIsNoRegion();
	LoopingSoundHandlesComeBack();
	AProjectilesVoiceSlotsComeBack();
	return 0;
}
