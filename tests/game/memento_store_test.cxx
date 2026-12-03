// MementoStore (src/game/battle/MementoStore.hxx) over a synthetic battle whose rings behave as the engine's: the frame
// key's rule against a Vfx container that kills by spawn id as Container slot 7 does, the ring timeline across a
// rollback and its resimulated saves, a round restart, the sound Actor left alone, objects born after the frame, the ring
// checks.

#include <memory>

#include "FakeBattle.hxx"
#include "game/battle/MementoStore.hxx"

using namespace sfxt_test;

namespace {

using TimeDirector = RingObject<0x200, 0x58, 0x100>;
using MatchDirector = RingObject<0x400, 0x1CC, 0x100>;
using PlainActor = RingObject<0x100, 0x20, 0x10>;

// Vfx::Impl::Container: its live objects carry the spawn clock they were stamped with (slot 11 through ActorMediator
// slot 19); its memento is its arena, which holds the objects that existed at the record. Its restore first kills every
// live object whose spawn id is greater than (int)id.hi (S 0x87BB64), then copies the arena of the id back.
struct Container : FakeObject<0x40> {
	static constexpr int kMax = 32;
	struct Arena {
		MementoId id{0xFFFFFFFF, 0xFFFFFFFF};
		int count = 0;
		std::array<std::int32_t, kMax> spawned{};
	};
	Arena live;
	std::array<Arena, 64> ring{};
	int next = 0;
	int dangling = 0; // after the last restore: live objects the restored arena has no state for
	int lost = 0;     // and objects the arena had that the kill took

	void Spawn(std::int32_t clock) { live.spawned[live.count++] = clock; }
	static bool Has(const Arena& a, std::int32_t spawn) {
		for (int i = 0; i < a.count; ++i) if (a.spawned[i] == spawn) return true;
		return false;
	}
	static int __fastcall Record(Container* self, void*, MementoId* id) {
		self->ring[self->next] = self->live;
		self->ring[self->next].id = *id;
		self->next = (self->next + 1) % 64;
		return 0;
	}
	static int __fastcall Restore(Container* self, void*, MementoId* id) {
		Arena kept;
		for (int i = 0; i < self->live.count; ++i) {
			if (self->live.spawned[i] <= static_cast<std::int32_t>(id->hi)) kept.spawned[kept.count++] = self->live.spawned[i];
		}
		self->live = kept;
		for (int back = 1; back <= 64; ++back) {
			const Arena& arena = self->ring[(self->next + 64 - back) % 64];
			if (arena.id != *id) continue;
			self->dangling = self->lost = 0;
			for (int i = 0; i < kept.count; ++i) self->dangling += !Has(arena, kept.spawned[i]);
			for (int i = 0; i < arena.count; ++i) self->lost += !Has(kept, arena.spawned[i]);
			return 1;
		}
		return 0;
	}
};

struct SoundActor : FakeObject<0x40> {
	bool restored = false;
	static int __fastcall Record(SoundActor*, void*, MementoId*) { return 0; }
	static int __fastcall Restore(SoundActor* self, void*, MementoId*) {
		self->restored = true; // the engine's would stop every real sound started after hi
		return 0;
	}
};

struct Battle {
	FakeVtables image;
	BattleAddresses a;
	FakeSystem system;
	FakeInput input;
	TimeDirector time;
	MatchDirector match;
	Container container;
	SoundActor sound;
	PlainActor fighter;

	Battle() {
		a.objects.timeDirector = TimeDirector::MakeVtable(image);
		a.objects.matchDirector = MatchDirector::MakeVtable(image);
		a.rings.Add(a.objects.timeDirector, 0x58); // their RING rows
		a.rings.Add(a.objects.matchDirector, 0x1CC);
		a.input.director = FakeInput::MakeVtable(image);
		a.objects.soundActor = image.Add({nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
		                                  reinterpret_cast<const void*>(&SoundActor::Record),
		                                  reinterpret_cast<const void*>(&SoundActor::Restore)});
		const Vtable containerVtable = image.Add({nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
		                                          reinterpret_cast<const void*>(&Container::Record),
		                                          reinterpret_cast<const void*>(&Container::Restore)});
		time.SetVtable(a.objects.timeDirector, image);
		match.SetVtable(a.objects.matchDirector, image);
		input.outer.SetVtable(a.input.director, image);
		sound.SetVtable(a.objects.soundActor, image);
		container.SetVtable(containerVtable, image);
		fighter.SetVtable(PlainActor::MakeVtable(image), image);
		system.actors.Set({fighter.Ptr(), container.Ptr(), sound.Ptr()});
		system.directors.Set({input.outer.Ptr(), time.Ptr(), match.Ptr()});
	}
	BattleSystem View() { return system.View(a, image); }

	// One System::Update (S 0x831140) as far as the clock goes: the actors' slot 8 (a spawn stamped with the clock), the
	// input director's slot 10 (the clock + 1), then the post job list (VfxPost) after it. A paused update skips the
	// substep: no increment, while the scene flow before it can still spawn.
	enum class Spawn { None, InSubstep, AfterIncrement, WhilePaused };
	void Update(Spawn spawn) {
		if (spawn == Spawn::WhilePaused) {
			container.Spawn(input.Clock());
			return;
		}
		if (spawn == Spawn::InSubstep) container.Spawn(input.Clock());
		input.SetClock(input.Clock() + 1);
		if (spawn == Spawn::AfterIncrement) container.Spawn(input.Clock());
	}
	void RecordWith(FrameKey key) {
		View().ForEachObject([&](void* object) {
			MementoId id = key;
			reinterpret_cast<int(__thiscall*)(void*, MementoId*)>((*static_cast<void***>(object))[6])(object, &id);
		});
	}
};

// Restore to the state after update U, after update U+1 spawned again: with the rule's key, exactly the objects that
// existed after U are left. One higher keeps U+1's object (no arena state behind it: the dangling Ecb of the effects
// design); one lower kills U's own. This is the test that fails with the off-by-one in either direction.
void TheFrameKeyKeepsExactlyTheObjectsOfItsFrame() {
	for (const int delta : {0, +1, -1}) {
		auto b = std::make_unique<Battle>();
		BattleSystem s = b->View();
		b->Update(Battle::Spawn::InSubstep); // A, stamped 0
		const FrameKey rule = RecordMementos(s, 1);
		const FrameKey key{1, rule.hi + static_cast<std::uint32_t>(delta)};
		if (delta != 0) b->RecordWith(key);
		b->Update(Battle::Spawn::InSubstep); // B, stamped 1
		RecordMementos(s, 2);
		CHECK_EQ(RestoreMementos(s, key).objects, 5);
		CHECK_EQ(b->container.dangling, delta > 0 ? 1 : 0);
		CHECK_EQ(b->container.lost, delta < 0 ? 1 : 0);
		CHECK(rule == (FrameKey{1, 0})); // after update 1 the clock reads 1
	}
}

// The rule errs one way only: a spawn after the clock's increment, or on an update the pause bits froze, carries the
// next update's stamp, so a restore to its own frame kills it (a lost effect, X1 measures how often); none dangles.
void SpawnsOutsideTheSubstepAreKilledNeverKept() {
	for (const Battle::Spawn spawn : {Battle::Spawn::AfterIncrement, Battle::Spawn::WhilePaused}) {
		auto b = std::make_unique<Battle>();
		BattleSystem s = b->View();
		b->Update(Battle::Spawn::InSubstep);
		b->Update(spawn);
		const FrameKey key = RecordMementos(s, 2);
		b->Update(Battle::Spawn::InSubstep);
		RestoreMementos(s, key);
		CHECK_EQ(b->container.dangling, 0);
		CHECK_EQ(b->container.lost, 1);
	}
}

// A rollback to frame 5 rewinds every ring's cursor to just after 5, so the resimulated saves of 6 and 7 overwrite the
// abandoned ones in place and a later restore finds the new 7 (section 2.2: one linear timeline).
void ARollbacksResimulatedSavesReplaceTheAbandonedOnes() {
	auto b = std::make_unique<Battle>();
	BattleSystem s = b->View();
	std::array<FrameKey, 11> keys{};
	std::array<std::int32_t, 11> clocks{};
	for (std::uint32_t f = 1; f <= 10; ++f) {
		b->Update(Battle::Spawn::None);
		b->time.SetState(100 + f);
		keys[f] = RecordMementos(s, f);
		clocks[f] = b->input.Clock();
	}
	CHECK(MementosHold(s, keys[5]));
	RestoreMementos(s, keys[5]);
	b->input.SetClock(clocks[5]); // the input window is an extra (E1), not a memento
	CHECK_EQ(b->time.State(), 105u);
	CHECK_EQ(b->time.Key().next, 5u);
	for (std::uint32_t f = 6; f <= 7; ++f) {
		b->Update(Battle::Spawn::None);
		b->time.SetState(200 + f);
		CHECK(RecordMementos(s, f) == keys[f]);
	}
	CHECK_EQ(b->time.Key().next, 7u);
	b->time.SetState(0);
	RestoreMementos(s, keys[7]);
	CHECK_EQ(b->time.State(), 207u);
	CHECK(!b->fighter.diedOnRestore);
}

void ARoundRestartDropsEveryKey() {
	auto b = std::make_unique<Battle>();
	BattleSystem s = b->View();
	b->Update(Battle::Spawn::None);
	const FrameKey key = RecordMementos(s, 1);
	CHECK(MementosHold(s, key));
	b->time.RoundRestart();
	b->match.RoundRestart();
	b->input.detail.RoundRestart();
	CHECK(!MementosHold(s, key));
	CHECK(CheckMementoRings(s).status == RingStatus::Ok); // the rings stay made
}

void TheSoundActorIsNeverRestored() {
	auto b = std::make_unique<Battle>();
	BattleSystem s = b->View();
	const FrameKey key = RecordMementos(s, 1);
	const MementoRestore restore = RestoreMementos(s, key);
	CHECK(restore.soundActorSkipped);
	CHECK(!b->sound.restored);
	CHECK_EQ(restore.objects, 5);
}

void AnObjectBornAfterTheFrameRunsItsNotSavedRule() {
	auto b = std::make_unique<Battle>();
	BattleSystem s = b->View();
	const FrameKey key = RecordMementos(s, 1);
	PlainActor late;
	late.SetVtable(PlainActor::MakeVtable(b->image), b->image);
	b->system.actors.Set({b->fighter.Ptr(), b->container.Ptr(), b->sound.Ptr(), late.Ptr()});
	RecordMementos(s, 2);
	RestoreMementos(s, key);
	CHECK(late.diedOnRestore);
	CHECK(!b->fighter.diedOnRestore);
}

void TheRingChecksReadEveryDirector() {
	auto b = std::make_unique<Battle>();
	BattleSystem s = b->View();
	CHECK_EQ(FindDirectorKeys(s).count, std::size_t(3)); // Time, Match, the input director's Detail::Director
	CHECK(CheckMementoRings(s).status == RingStatus::Uninitialised);
	b->match.capacity = 10;
	RecordMementos(s, 1);
	const RingCheck shallow = CheckMementoRings(s);
	CHECK(shallow.status == RingStatus::TooShallow);
	CHECK_EQ(shallow.capacity, 10u);
	CHECK_EQ(shallow.vtable, BattleSystem::VtableOf(b->match.Ptr()));

	auto fresh = std::make_unique<Battle>();
	BattleSystem t = fresh->View();
	RecordMementos(t, 1);
	CHECK(CheckMementoRings(t).status == RingStatus::Ok);
	fresh->system.directors.Set({});
	CHECK(CheckMementoRings(t).status == RingStatus::NoDirectors);
	CHECK(!MementosHold(t, FrameKey{1, 0xFFFFFFFF}));
}

void TheClockIsMinusOneWithoutAnInputDirector() {
	auto b = std::make_unique<Battle>();
	b->system.directors.Set({b->time.Ptr()});
	CHECK_EQ(b->View().SpawnClock(), -1);
	CHECK(FrameKeyAfterUpdate(7, -1) == (FrameKey{7, 0xFFFFFFFE}));
	CHECK(FrameKeyAfterUpdate(7, 0) == (FrameKey{7, 0xFFFFFFFF})); // a round's first frame: every Vfx object goes
}

} // namespace

int main() {
	TheFrameKeyKeepsExactlyTheObjectsOfItsFrame();
	SpawnsOutsideTheSubstepAreKilledNeverKept();
	ARollbacksResimulatedSavesReplaceTheAbandonedOnes();
	ARoundRestartDropsEveryKey();
	TheSoundActorIsNeverRestored();
	AnObjectBornAfterTheFrameRunsItsNotSavedRule();
	TheRingChecksReadEveryDirector();
	TheClockIsMinusOneWithoutAnInputDirector();
	return 0;
}
