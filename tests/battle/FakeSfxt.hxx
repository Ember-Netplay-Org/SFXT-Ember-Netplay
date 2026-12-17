// A small SFxT battle that GameBattle can drive for real: its System::Update and its input director's readPads are
// functions in a fake exe image (tests/game/FakeImage.hxx), hooked through the same HookSet, BattleDriver and PadIo as the
// game's, and the "update" behind them plays a deterministic fight on objects laid out where the state graft looks: the
// engine's memento rings (made on the first record, newest first with the cursor rewound, invalidated by a round
// restart), every region of the gap list, the scene machine, the sim stream in the EmRandom singleton's seed. So a test
// runs the whole stack (session or synctest -> GameBattle -> SimFrame -> the trampoline -> the fight, and the stores)
// with no game. x86 only, as the engine's 32-bit layouts are.
//
// The fight: two fighters close in and punch on the pads the input director read the frame before (its one-frame lag);
// a hit's damage draws on the sim stream and on the hitter's voice counter; a round has an intro (inputs ignored), runs
// until a KO or a time-out, freezes (pause mask, freeze countdown), breaks in the Finish scene and restarts (every ring
// invalidated, the clock back at 0); two rounds won is the match, counted in both teams' results at its last KO, and
// the next match starts after its break. Where each piece lives:
//
//   input director  +0x2C pads, +0x3C used pads, +0x58 clock (E1); its memento: +0xB4 the punches pressed
//   fighter p       memento: +0x100 health; +0x70 hitstun (E4); +0x2000 x (E2); action +0x600 attack (E3);
//                   voice +0x174 voice counter (E8)
//   match director  memento: +0x9C round flags (bit 16 running); +0x1E4 freeze countdown (E7)
//   time director   memento: +0x80 rounds played; time state +0x200 round timer, +0x210 intro, +0x214 break (E5),
//                   teams +0x44 matches played, +0x50 rounds won (E5)
//   control         +0x14 pause mask (E6)
//   scene machine   +0x20 scene, +0x38 pending, +0x74 request "Fight" / "Finish" (FlowState)
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "FakeBattle.hxx"
#include "FakeImage.hxx"
#include "battle/GameBattle.hxx"
#include "game/battle/BattleSound.hxx"
#include "game/battle/DemoSkips.hxx"
#include "game/battle/EngineCalls.hxx"
#include "game/battle/HudUndo.hxx"

namespace sfxt_test {

// Pad bits the fake reads.
enum FakePad : std::uint16_t { kBack = 1u << 0, kForward = 1u << 1, kPunch = 1u << 3 };

// An object that records into a ring of its own, as the engine's do: an 8-byte memento {its vftable word, one state
// word at StateOffset}, the ring made on the first record with Initialize's byte count (so GameMementoKey::MementoSize
// reads 8).
template <std::size_t Size, std::size_t KeyOffset, std::size_t StateOffset> struct Ringed : FakeObject<Size> {
	static constexpr std::uint32_t kCapacity = 50;
	struct Memento {
		std::uint32_t vtable;
		std::uint32_t state;
	};
	std::array<Memento, kCapacity> mementos{};
	std::array<MementoRingEntry, kCapacity> metadata{};

	GameMementoKey& Key() { return *reinterpret_cast<GameMementoKey*>(this->bytes.data() + KeyOffset); }
	std::uint32_t State() const { return this->template Get<std::uint32_t>(StateOffset); }
	void SetState(std::uint32_t v) { this->Set(StateOffset, v); }

	static int __fastcall Record(Ringed* self, void*, MementoId* id) {
		GameMementoKey& key = self->Key();
		if (!key.mementoable) {
			key = GameMementoKey{self, self->metadata.data(), kCapacity, self->mementos.data(),
			                     kCapacity * (sizeof(Memento) + GameMementoKey::kMetadataEntryBytes), 0};
			for (MementoRingEntry& e : self->metadata) e = {0xFFFFFFFF, 0xFFFFFFFF, nullptr};
		}
		self->mementos[key.next] = {0xC0DE, self->State()};
		key.metadata[key.next] = {id->lo, id->hi, &self->mementos[key.next]};
		if (++key.next >= key.capacity) key.next = 0;
		return 0;
	}
	static int __fastcall Restore(Ringed* self, void*, MementoId* id) {
		GameMementoKey& key = self->Key();
		for (std::uint32_t back = 1; key.mementoable && back <= key.capacity; ++back) {
			const std::uint32_t i = (key.next + key.capacity - back) % key.capacity;
			if (key.metadata[i].lo == id->lo && key.metadata[i].hi == id->hi) {
				key.next = (i + 1) % key.capacity;
				self->SetState(static_cast<const Memento*>(key.metadata[i].memento)->state);
				return 1;
			}
		}
		return 0;
	}
	void RoundRestart() {
		GameMementoKey& key = Key();
		for (std::uint32_t i = 0; key.mementoable && i < key.capacity; ++i) key.metadata[i].lo = key.metadata[i].hi = 0xFFFFFFFF;
		key.next = 0;
	}
	static Vtable MakeVtable(FakeVtables& image) {
		return image.Add({nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, reinterpret_cast<const void*>(&Record),
		                  reinterpret_cast<const void*>(&Restore)});
	}
};

using FakeFighter = Ringed<0x3800, 0x3704, 0x100>;
using FakeMatch = Ringed<0x200, 0x1CC, 0x9C>;
using FakeTime = Ringed<0x100, 0x58, 0x80>;
using FakeInputDetailRing = Ringed<0x20200, 0x2012C, 0xB4>;

// What one process's tests share: the fake exe's code (update, destructor, readPads), the address table over it and the
// fake vftables, and the hooks the game layer installs once per process (BattleDriver, PadIo).
class FakeProcess {
public:
	static FakeProcess& Get();

	const BattleAddresses& Addresses() const { return a_; }
	const void* VtableImage() const { return vtables_.Image(); }
	PadIo& Pads() { return pads_; }
	std::uint32_t& Seed(); // the EmRandom singleton's seed
	// The update and readPads as the game calls them (through the hooks).
	int CallUpdate(void* system) const;
	int ReadPads(std::uint8_t* director) const;

	// The vftables of the fake's classes.
	Vtable fighter, match, time, inputOuter, inputDetail, sound, cockpit, fightScene, finishScene, system, teamActor, teamStatus;

	// The battle driver every update of the process goes to: onUpdate when set (a test's lab or session loop), else the
	// game's own update.
	struct Driver final : BattleDriver {
		std::function<int(BattleUpdate&)> onUpdate;
		int Update(BattleUpdate& update) override { return onUpdate ? onUpdate(update) : update.RunOriginal(); }
		void BattleGone(void*) override {}
	};
	Driver& Drive();

private:
	FakeProcess();
	FakeImage code_{0};
	FakeVtables vtables_;
	BattleAddresses a_;
	PadIo pads_;
	HookSet hooks_;
	std::unique_ptr<Driver> driver_;
};

// The engine calls the graft makes, over the fake's objects. forgetVoice: the voice getter hands out nothing, so the
// gap list never saves E8 although the fight reads it (a store that forgets one extra).
struct FakeEngine final : EngineCalls {
	class FakeSfxt* battle = nullptr;
	bool forgetVoice = false;
	std::uint8_t* ActionComponent(void* fighter) override;
	std::uint8_t* VoiceComponent(void* fighter) override;
	std::uint8_t* TimeState(void* timeDirector) override;
	std::uint8_t* ReplayRecorder() override { return nullptr; }
	void ExitScene(std::uint8_t* machine) override;
	void EnterScene(std::uint8_t* machine) override;
};

// The sounds of a game that makes none.
struct SilentSound final : SoundGame {
	std::uint32_t PlayReal(const sfxt::net::SoundArgs&) override { return 0; }
	int StopReal(void*, std::uint32_t) override { return 0; }
	bool PlayRefused(void*) const override { return true; }
	std::size_t Capacity(void*, int) const override { return 0; }
	bool IsPlaying(void*, std::uint32_t) const override { return false; }
	bool SetStartMs(void*, std::uint32_t, int) override { return false; }
	unsigned TakeStartMisses() override { return 0; }
	std::uint32_t CueLengthMs(int, int) const override { return 0; }
	FollowResult Follow(const sfxt::net::Sound&) override { return FollowResult::Ended; }
	ChainStep RunVoiceChain(std::uint32_t) override { return {}; }
	SoundCallbacks Callbacks() const override { return {}; }
	VoiceSim Voices() const override { return VoiceSim::Absent; }
};

class FakeSfxt {
public:
	static constexpr int kIntroFrames = 20, kBreakFrames = 40, kRoundFrames = 400, kHealth = 100;

	FakeSfxt();
	FakeSfxt(const FakeSfxt&) = delete;
	FakeSfxt& operator=(const FakeSfxt&) = delete;
	~FakeSfxt();

	void* System() { return system_.system.Ptr(); }
	sfxt::battle::GameBattle& Game() { return *game_; }
	FakeEngine& Engine() { return engine_; }

	// One frame of the game: what System::Update does, behind the trampoline.
	int Update();
	// What the pad manager holds for each slot: readPads copies it into the director.
	std::array<std::uint32_t, 4> hardware{};
	// The flow asks for the WIN screen, as the game's does once a match is over; and the Restart messages System vf10 has
	// taken.
	void AskForTheWin() { Request("MatchResultDemo"); }
	void AskForTheIntro() { Request("IntroDemo"); }
	void AskForTheFloorChange() { Request("FloorChangeDemo"); }
	int RestartPosts() const { return static_cast<int>(system_.system.Get<std::uint32_t>(FakeSystem::kRestarts)); }

	// Opt-in team actors carrying Cross Gauge status components (for gauge-refill tests; absent by default).
	void AttachTeamGauges(std::int32_t cap);
	std::int32_t TeamGauge(int team) const;
	void SetTeamGauge(int team, std::int32_t value);

	// GameBattle's log lines.
	std::vector<std::string> log;

	// Readings for the tests.
	int updates = 0;
	bool soundRestored = false;
	int hudOverUndo = 0; // undos that asked for more entries than the cockpit's history held
	int HudHistory() const { return cockpit_.history; }
	bool InFight() const;
	bool RoundRunning() const { return (match_.State() & kRunning) != 0; }
	int Health(int p) const { return static_cast<int>(fighter_[p].State()); }
	int RoundsWon(int side) const { return teams_.Get<int>(side * 0x304 + 0x50); }
	int MatchesPlayed(int side) const { return teams_.Get<int>(side * 0x304 + 0x44); }
	std::int32_t Clock() const { return input_.detail.Get<std::int32_t>(0x58); }
	std::uint8_t* InputDetail() { return input_.detail.bytes.data(); }

private:
	friend struct FakeEngine;
	static constexpr std::uint32_t kRunning = 0x10000;
	struct Input {
		FakeObject<0x60> outer;
		FakeInputDetailRing detail;
		Input() { outer.Set(0x54, detail.Ptr()); }
		static int __fastcall Record(FakeObject<0x60>* self, void*, MementoId* id);
		static int __fastcall Restore(FakeObject<0x60>* self, void*, MementoId* id);
	};

	void Fight(std::uint32_t random);
	void KnockOut();
	void RestartRound();
	void Request(const char* scene);
	bool Requested(const char* scene) const;
	void ResetFighters();

	FakeSystem system_;
	Input input_;
	FakeFighter fighter_[2];
	FakeObject<0x1000> action_[2];
	FakeObject<0x200> voice_[2];
	FakeMatch match_;
	FakeTime time_;
	FakeObject<0x600> timeState_;
	FakeObject<0x304 * 2> teams_;
	FakeObject<0x100> machine_, fightScene_, finishScene_;
	struct SoundActor : FakeObject<0x40> {
		static int __fastcall Record(SoundActor*, void*, MementoId*) { return 0; }
		static int __fastcall Restore(SoundActor* self, void*, MementoId*);
		FakeSfxt* owner = nullptr;
	} soundActor_;
	// The HUD cockpit's history as the engine keeps it (HudUndo.hxx): each record commits one entry (30 at most), each
	// restore undoes as many as the undo hook decides, asked with an engine count no test trusts (kEngineUndo).
	struct Cockpit : FakeObject<0x100> {
		static constexpr int kHistory = 30, kEngineUndo = 1000;
		static int __fastcall Record(Cockpit* self, void*, MementoId*);
		static int __fastcall Restore(Cockpit* self, void*, MementoId*);
		FakeSfxt* owner = nullptr;
		int history = 0;
	} cockpit_;
	struct TeamActor : FakeObject<0x60> {
		static int __fastcall Record(TeamActor*, void*, MementoId*) { return 0; }
		static int __fastcall Restore(TeamActor*, void*, MementoId*) { return 0; }
	} teamActor_[2];
	struct ComponentRef {
		void* component = nullptr;
		void* control = nullptr;
	};
	static_assert(sizeof(ComponentRef) == 8, "MSVC shared_ptr<Component> entry");
	std::array<ComponentRef, 1> teamComponents_[2]{};
	FakeObject<0x40> teamStatus_[2];

	FakeEngine engine_;
	SilentSound sound_;
	BattleSound battleSound_{sound_};
	HudUndo hud_;
	BattleEffects effects_;
	BattlePatches patches_;
	DemoSkips demoSkips_;
	std::unique_ptr<sfxt::battle::GameBattle> game_;
	friend class FakeProcess;
};

} // namespace sfxt_test
