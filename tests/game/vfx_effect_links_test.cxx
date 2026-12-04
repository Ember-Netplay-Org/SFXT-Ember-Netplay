// VfxEffectLinks (src/game/battle/VfxEffectLinks): every Vfx object's link to its effect (its particle or trace visual's
// resource index, Ecb and control block) saved with a frame and put back after the pools. The game's kill clears the
// link and frees the control block; a restore must bring the link back with the effect, or the replay's kill destroys
// nothing (the effect leaks) and the object is dead at once (no link: the age step answers "dead").
#include <array>
#include <cstdint>

#include "FakeBattle.hxx"
#include "game/battle/VfxContainer.hxx"
#include "game/battle/VfxEffectLinks.hxx"

using namespace sfxt_test;
namespace layout = sfxt::game::vfx_container;
namespace visual = sfxt::game::particle_visual;

namespace {

constexpr std::uint16_t kCapacity = 3;
constexpr VfxEffectLinks::Engines kBoth{true, true};

std::uint32_t Address(const void* p) {
	return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(p));
}

// A shared_ptr control block with the game's two release slots: slot 1 the deleter, slot 0 delete (with 1).
struct FakeControl {
	const void* const* vftable;
	long uses = 1, weaks = 1;
	int destroyed = 0, deleted = 0;

	static void __fastcall Delete(FakeControl* self, void*, int flag) { self->deleted += flag; }
	static void __fastcall Destroy(FakeControl* self, void*) { ++self->destroyed; }
	static inline const void* const kSlots[2] = {reinterpret_cast<const void*>(&Delete), reinterpret_cast<const void*>(&Destroy)};
	FakeControl() : vftable(kSlots) {}
};

struct Battle {
	FakeVtables image;
	BattleAddresses a;
	FakeSystem system;
	FakeObject<0x8E0> container;
	std::array<FakeObject<0x80>, kCapacity> actors{};
	std::array<FakeObject<0x110>, kCapacity> visuals{};
	std::array<FakeObject<0xC0>, kCapacity> settings{}; // each object's SettingComponent (its +0x60), not its visual
	std::array<FakeObject<0x10>, kCapacity> others{};                  // another component of each actor
	std::array<std::array<VfxShared, 2>, kCapacity> components{};      // each actor's component vector's buffer

	Battle() {
		a.objects.vfxContainer = image.Add({nullptr});
		a.objects.vfxParticleVisual = image.Add({nullptr});
		a.objects.vfxTraceVisual = image.Add({nullptr});
		const Vtable other = image.Add({nullptr});
		container.SetVtable(a.objects.vfxContainer, image);
		system.actors.Set({container.Ptr()});
		container.Set<std::uint16_t>(layout::kCapacity, kCapacity);
		for (std::uint32_t i = 0; i < kCapacity; ++i) {
			container.Set<VfxShared>(layout::kObjects + i * sizeof(VfxShared), VfxShared{Address(actors[i].Ptr()), 0});
			visuals[i].SetVtable(a.objects.vfxParticleVisual, image);
			others[i].SetVtable(other, image);
			components[i] = {VfxShared{Address(others[i].Ptr()), 0}, VfxShared{Address(visuals[i].Ptr()), 0}};
			actors[i].Set<std::uint32_t>(0x38, Address(components[i].data()));
			actors[i].Set<std::uint32_t>(0x3C, Address(components[i].data() + 2));
			actors[i].Set<std::uint32_t>(0x40, Address(components[i].data() + 2));
			actors[i].Set<std::uint32_t>(sfxt::game::vfx_visual::kVisual, Address(settings[i].Ptr())); // the SettingComponent (weak_ptr)
			Unlink(i);
		}
	}
	BattleSystem System() { return system.View(a, image); }
	// The spawn (S 0x86FC50): a new effect and control block.
	void Link(std::size_t i, std::int32_t resource, std::uint32_t ecb, FakeControl& control) {
		visuals[i].Set(visual::kResource, resource);
		visuals[i].Set(visual::kEcb, ecb);
		visuals[i].Set(visual::kControl, Address(&control));
	}
	// The kill (S 0x86FA10): the effect destroyed, the control block released, the link cleared.
	void Unlink(std::size_t i) {
		visuals[i].Set(visual::kResource, std::int32_t{-1});
		visuals[i].Set(visual::kEcb, std::uint32_t{0});
		visuals[i].Set(visual::kControl, std::uint32_t{0});
	}
	VfxEffectLink LinkOf(std::size_t i) { return VfxEffectLinks::Read(reinterpret_cast<std::uintptr_t>(visuals[i].Ptr())); }
};

} // namespace

void ALinkAKillClearedComesBack() {
	Battle b;
	FakeControl control;
	b.Link(0, 3, 0xAAA0, control);
	VfxEffectLinks links;
	links.Save(10, b.System());
	b.Unlink(0); // the first play's reclaim killed object 0 in the update of 10
	const VfxEffectLinksRestore r = links.Restore(10, kBoth);
	CHECK(r.written == 1);
	CHECK(r.released == 0);
	const VfxEffectLink back = b.LinkOf(0);
	CHECK(back.resource == 3);
	CHECK(back.ecb == 0xAAA0); // the replay's kill destroys this effect, as the first play's did
	CHECK(back.control == 0);  // the block the kill freed is never written back
	CHECK(b.LinkOf(1).ecb == 0);
}

void ASpawnTheRestoreKilledKeepsNoLink() {
	Battle b;
	VfxEffectLinks links;
	links.Save(10, b.System());
	FakeControl control;
	b.Link(1, 5, 0xBBB0, control); // spawned in the update of 10
	b.Unlink(1);                   // the containers' restore killed it (born after the frame)
	const VfxEffectLinksRestore r = links.Restore(10, kBoth);
	CHECK(r.written == 0);
	CHECK(b.LinkOf(1).ecb == 0);
}

void ALinkMadeAfterTheFrameIsReleased() {
	Battle b;
	VfxEffectLinks links;
	links.Save(10, b.System());
	FakeControl control;
	b.Link(2, 7, 0xCCC0, control);
	const VfxEffectLinksRestore r = links.Restore(10, kBoth);
	CHECK(r.written == 1);
	CHECK(r.released == 1);
	CHECK(control.uses == 0);
	CHECK(control.destroyed == 1);
	CHECK(control.deleted == 1);
	CHECK(b.LinkOf(2).ecb == 0);
	CHECK(b.LinkOf(2).resource == -1);
}

void AShareControlBlockIsOnlyCountedDown() {
	Battle b;
	VfxEffectLinks links;
	links.Save(10, b.System());
	FakeControl control;
	control.uses = 2;
	b.Link(2, 7, 0xCCC0, control);
	links.Restore(10, kBoth);
	CHECK(control.uses == 1);
	CHECK(control.destroyed == 0);
	CHECK(control.deleted == 0);
}

void UnchangedUnsavedAndGoneAreLeftAlone() {
	Battle b;
	FakeControl control;
	b.Link(0, 3, 0xAAA0, control);
	VfxEffectLinks links;
	links.Save(10, b.System());
	CHECK(links.Restore(10, kBoth).written == 0);
	CHECK(b.LinkOf(0).control == Address(&control)); // the same life: its own block stays
	CHECK(links.Restore(11, kBoth).written == 0);
	b.Unlink(0);
	b.visuals[0].Set<std::uint32_t>(0, 0); // no longer the class saved
	const VfxEffectLinksRestore r = links.Restore(10, kBoth);
	CHECK_EQ(r.gone, 1); // only object 0's component changed class
	CHECK(r.written == 0);
	CHECK(b.LinkOf(0).ecb == 0);
	links.Clear();
	b.visuals[0].SetVtable(b.a.objects.vfxParticleVisual, b.image);
	CHECK(links.Restore(10, kBoth).written == 0);
}

// A trace visual (a sword trail) keeps its link in the same words; each kind's links come back only with its own engine.
void EachVisualComesBackWithItsEngine() {
	Battle b;
	b.visuals[1].SetVtable(b.a.objects.vfxTraceVisual, b.image);
	FakeControl particle, trace;
	b.Link(0, 3, 0xAAA0, particle);
	b.Link(1, 4, 0xDDD0, trace);
	VfxEffectLinks links;
	links.Save(10, b.System());
	b.Unlink(0);
	b.Unlink(1);
	CHECK(links.Restore(10, {false, true}).written == 1); // the trails came back, the Eva pools did not
	CHECK(b.LinkOf(0).ecb == 0);
	CHECK(b.LinkOf(1).ecb == 0xDDD0);
	CHECK(b.LinkOf(1).resource == 4);
	CHECK(links.Restore(10, {true, false}).written == 1);
	CHECK(b.LinkOf(0).ecb == 0xAAA0);
}

// A visual's cancel request (+0xB8, set by Container::vf22, carried out by the next update's VfxCancel task) is the frame's:
// one made after the frame is withdrawn, one carried out after it is made again, whatever the engines did.
void CancelRequestsAreTheFrames() {
	namespace visual_words = sfxt::game::vfx_visual;
	Battle b;
	b.settings[2].Set<std::uint32_t>(visual_words::kCancel, 1); // requested before the frame
	VfxEffectLinks links;
	links.Save(10, b.System());
	b.settings[0].Set<std::uint32_t>(visual_words::kCancel, 1); // a cancelled move asks for object 0 after the frame
	b.settings[2].Set<std::uint32_t>(visual_words::kCancel, 0); // the task stopped object 2 and cleared its request
	const VfxEffectLinksRestore r = links.Restore(10, {false, false});
	CHECK_EQ(r.visualWords, 2);
	CHECK_EQ(b.settings[0].Get<std::uint32_t>(visual_words::kCancel), 0u);
	CHECK_EQ(b.settings[2].Get<std::uint32_t>(visual_words::kCancel), 1u);
	CHECK_EQ(b.settings[1].Get<std::uint32_t>(visual_words::kCancel), 0u);
	CHECK_EQ(links.Restore(10, {false, false}).visualWords, 0);
}

// The events gate (+0xBC) and the time scale (+0x9C) the object's own update works out are the frame's too (E14): the
// first play's update after a cancel cleared the gate, and a replay that kept it cleared fired none of the cancel's
// follow-up effects.
void EventsGateAndTimeScaleAreTheFrames() {
	namespace visual_words = sfxt::game::vfx_visual;
	Battle b;
	b.settings[1].Set<std::uint32_t>(visual_words::kEventsGate, 1);
	b.settings[1].Set<std::uint32_t>(visual_words::kTimeScale, 0x10000);
	VfxEffectLinks links;
	links.Save(10, b.System());
	b.settings[1].Set<std::uint32_t>(visual_words::kEventsGate, 0);    // the update after the cancel
	b.settings[1].Set<std::uint32_t>(visual_words::kTimeScale, 0x8000); // slowed
	CHECK_EQ(links.Restore(10, {true, true}).visualWords, 1);           // one visual, both words
	CHECK_EQ(b.settings[1].Get<std::uint32_t>(visual_words::kEventsGate), 1u);
	CHECK_EQ(b.settings[1].Get<std::uint32_t>(visual_words::kTimeScale), 0x10000u);
	CHECK_EQ(links.Restore(10, {true, true}).visualWords, 0);
}

int main() {
	ALinkAKillClearedComesBack();
	ASpawnTheRestoreKilledKeepsNoLink();
	ALinkMadeAfterTheFrameIsReleased();
	AShareControlBlockIsOnlyCountedDown();
	UnchangedUnsavedAndGoneAreLeftAlone();
	EachVisualComesBackWithItsEngine();
	CancelRequestsAreTheFrames();
	EventsGateAndTimeScaleAreTheFrames();
	return 0;
}