#include "FakeSfxt.hxx"

#include "game/battle/ActorComponents.hxx"
#include "game/battle/TeamGauge.hxx"

#include <algorithm>
#include <cstdlib>

namespace sfxt_test {
namespace {

constexpr std::size_t kUpdate = 0x3000, kDestructor = 0x3100, kReadPads = 0x3200;
// `push ebp; mov ebp, esp; pop ebp; mov eax, imm32; jmp eax`: a function of the fake exe that Detours can hook (its first
// nine bytes move to the trampoline as they are) and that goes on into a C++ function with the same convention.
const short kJumpPrologue[] = {0x55, 0x8B, 0xEC, 0x5D, 0xB8};
const short kDestructorPrologue[] = {0x55, 0x8B, 0xEC, 0x8B, 0xC1};

constexpr std::size_t kPads = 0x2C, kUsedPads = 0x3C, kClock = 0x58, kPresses = 0xB4;
constexpr std::size_t kHealth = 0x100, kHitstun = 0x70, kX = 0x2000, kAttack = 0x600, kVoice = 0x174;
constexpr std::size_t kFreeze = 0x1E4, kPause = 0x14;
constexpr std::size_t kTimer = 0x200, kIntro = 0x210, kBreak = 0x214, kTeams = 0x74, kTeamSize = 0x304, kMatchesPlayed = 0x44,
                      kRoundsWon = 0x50;
constexpr std::size_t kScene = 0x20, kPending = 0x38, kRequest = 0x74;

std::vector<FakeSfxt*>& Battles() {
	static std::vector<FakeSfxt*> battles;
	return battles;
}

void PutJump(FakeImage& image, std::size_t at, const void* to) {
	const auto target = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(to));
	image.Put(at, {0x55, 0x8B, 0xEC, 0x5D, 0xB8});
	std::memcpy(image.At(at + 5), &target, 4);
	image.Put(at + 9, {0xFF, 0xE0});
}

int __fastcall UpdateEntry(void* system, void*) {
	for (FakeSfxt* battle : Battles())
		if (battle->System() == system) return battle->Update();
	CHECK(false && "an update of no fake battle");
	return 0;
}

int __fastcall ReadPadsEntry(std::uint8_t* director, void*) {
	for (FakeSfxt* battle : Battles()) {
		if (battle->InputDetail() != director) continue;
		std::memcpy(director + kPads, battle->hardware.data(), sizeof battle->hardware);
		return 1;
	}
	CHECK(false && "a pad read of no fake battle");
	return 0;
}

template <class T> T Read(const std::uint8_t* at) {
	T value;
	std::memcpy(&value, at, sizeof value);
	return value;
}
template <class T> void Write(std::uint8_t* at, T value) {
	std::memcpy(at, &value, sizeof value);
}

} // namespace

FakeProcess& FakeProcess::Get() {
	static FakeProcess process;
	return process;
}

FakeProcess::FakeProcess() : driver_(std::make_unique<Driver>()) {
	PutJump(code_, kUpdate, reinterpret_cast<const void*>(&UpdateEntry));
	code_.Put(kDestructor, {0x55, 0x8B, 0xEC, 0x8B, 0xC1, 0x5D, 0xC2, 0x04, 0x00});
	PutJump(code_, kReadPads, reinterpret_cast<const void*>(&ReadPadsEntry));
	a_.system.update = Code{kPreferredBase + kUpdate, kJumpPrologue};
	a_.system.destructor = Code{kPreferredBase + kDestructor, kDestructorPrologue};
	a_.input.readPads = Code{kPreferredBase + kReadPads, kJumpPrologue};

	inputOuter = vtables_.Add({nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
	                           reinterpret_cast<const void*>(&FakeSfxt::Input::Record), reinterpret_cast<const void*>(&FakeSfxt::Input::Restore)});
	inputDetail = vtables_.Add({nullptr});
	fighter = FakeFighter::MakeVtable(vtables_);
	match = FakeMatch::MakeVtable(vtables_);
	time = FakeTime::MakeVtable(vtables_);
	sound = vtables_.Add({nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, reinterpret_cast<const void*>(&FakeSfxt::SoundActor::Record),
	                      reinterpret_cast<const void*>(&FakeSfxt::SoundActor::Restore)});
	cockpit = vtables_.Add({nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, reinterpret_cast<const void*>(&FakeSfxt::Cockpit::Record),
	                        reinterpret_cast<const void*>(&FakeSfxt::Cockpit::Restore)});
	fightScene = vtables_.Add({nullptr});
	finishScene = vtables_.Add({nullptr});
	// The fake System's vftable: vf9 finished and vf10 the SystemMessage post, the two slots the game side calls.
	system = vtables_.Add({nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
	                       reinterpret_cast<const void*>(&FakeSystem::Finished), reinterpret_cast<const void*>(&FakeSystem::Post)});
	teamActor = vtables_.Add({nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
	                          reinterpret_cast<const void*>(&FakeSfxt::TeamActor::Record),
	                          reinterpret_cast<const void*>(&FakeSfxt::TeamActor::Restore)});
	teamStatus = vtables_.Add({nullptr});
	a_.input.director = inputOuter;
	a_.input.detailDirector = inputDetail;
	a_.objects.charaActor = fighter;
	a_.objects.matchDirector = match;
	a_.objects.timeDirector = time;
	a_.objects.soundActor = sound;
	a_.objects.hudCockpit = cockpit;
	a_.objects.systemMessage = system;
	a_.objects.teamActor = teamActor;
	a_.objects.teamStatus = teamStatus;
	a_.flow.fightScene = fightScene;
	a_.rng.emRandom = vtables_.Add({nullptr});
	a_.rng.emRandomSingleton = Global{vtables_.Add({nullptr}).va}; // a word of the fake image: the singleton's seed
	// The job scheduler: words of the fake image up to its worker switch (+0x40), which SimFrame clears around each update.
	a_.jobs.scheduler = Global{vtables_.Add({nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
	                                         nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr}).va};
	a_.rings.Add(time, 0x58);
	a_.rings.Add(match, 0x1CC);
	a_.rings.Add(fighter, 0x3704);

	InstallBattleDriver(hooks_, a_, code_.At(0));
	pads_.InstallInto(hooks_, a_, code_.At(0));
	CHECK(hooks_.Commit());
	SetBattleDriver(driver_.get());
}

std::uint32_t& FakeProcess::Seed() {
	return *reinterpret_cast<std::uint32_t*>(Resolve(a_.rng.emRandomSingleton.va, vtables_.Image()));
}

int FakeProcess::CallUpdate(void* system) const {
	return reinterpret_cast<int(__thiscall*)(void*)>(code_.At(kUpdate))(system);
}

int FakeProcess::ReadPads(std::uint8_t* director) const {
	return reinterpret_cast<int(__thiscall*)(std::uint8_t*)>(code_.At(kReadPads))(director);
}

FakeProcess::Driver& FakeProcess::Drive() {
	return *driver_;
}

int __fastcall FakeSfxt::Input::Record(FakeObject<0x60>* self, void*, MementoId* id) {
	return FakeInputDetailRing::Record(self->Get<FakeInputDetailRing*>(0x54), nullptr, id);
}
int __fastcall FakeSfxt::Input::Restore(FakeObject<0x60>* self, void*, MementoId* id) {
	return FakeInputDetailRing::Restore(self->Get<FakeInputDetailRing*>(0x54), nullptr, id);
}
int __fastcall FakeSfxt::Cockpit::Record(Cockpit* self, void*, MementoId*) {
	self->history = std::min(self->history + 1, kHistory);
	return 0;
}
int __fastcall FakeSfxt::Cockpit::Restore(Cockpit* self, void*, MementoId*) {
	const int undo = self->owner->hud_.UndoCount(kEngineUndo);
	if (undo > self->history) ++self->owner->hudOverUndo;
	self->history -= std::min(self->history, undo);
	return 0;
}
int __fastcall FakeSfxt::SoundActor::Restore(SoundActor* self, void*, MementoId*) {
	self->owner->soundRestored = true; // the graft must never restore the sound Actor (R12)
	return 0;
}

std::uint8_t* FakeEngine::ActionComponent(void* fighter) {
	for (int p = 0; p < 2; ++p)
		if (battle->fighter_[p].Ptr() == fighter) return battle->action_[p].bytes.data();
	return nullptr;
}
std::uint8_t* FakeEngine::VoiceComponent(void* fighter) {
	if (forgetVoice) return nullptr;
	for (int p = 0; p < 2; ++p)
		if (battle->fighter_[p].Ptr() == fighter) return battle->voice_[p].bytes.data();
	return nullptr;
}
std::uint8_t* FakeEngine::TimeState(void*) {
	return battle->timeState_.bytes.data();
}
void FakeEngine::ExitScene(std::uint8_t* machine) {
	Write<void*>(machine + kScene, nullptr);
}
void FakeEngine::EnterScene(std::uint8_t* machine) {
	Write<void*>(machine + kScene, battle->Requested("Fight") ? battle->fightScene_.Ptr() : battle->finishScene_.Ptr());
}

FakeSfxt::FakeSfxt() {
	FakeProcess& process = FakeProcess::Get();
	const void* image = process.VtableImage();
	input_.outer.Set(0, reinterpret_cast<std::uintptr_t>(Resolve(process.inputOuter.va, image)));
	input_.detail.Set(0, reinterpret_cast<std::uintptr_t>(Resolve(process.inputDetail.va, image)));
	for (FakeFighter& f : fighter_) f.Set(0, reinterpret_cast<std::uintptr_t>(Resolve(process.fighter.va, image)));
	match_.Set(0, reinterpret_cast<std::uintptr_t>(Resolve(process.match.va, image)));
	time_.Set(0, reinterpret_cast<std::uintptr_t>(Resolve(process.time.va, image)));
	soundActor_.Set(0, reinterpret_cast<std::uintptr_t>(Resolve(process.sound.va, image)));
	cockpit_.Set(0, reinterpret_cast<std::uintptr_t>(Resolve(process.cockpit.va, image)));
	fightScene_.Set(0, reinterpret_cast<std::uintptr_t>(Resolve(process.fightScene.va, image)));
	finishScene_.Set(0, reinterpret_cast<std::uintptr_t>(Resolve(process.finishScene.va, image)));
	soundActor_.owner = cockpit_.owner = this;
	system_.system.Set(0, reinterpret_cast<std::uintptr_t>(Resolve(process.system.va, image)));
	system_.actors.Set({fighter_[0].Ptr(), fighter_[1].Ptr(), soundActor_.Ptr(), cockpit_.Ptr()});
	system_.directors.Set({input_.outer.Ptr(), match_.Ptr(), time_.Ptr()});
	system_.SetMachine(machine_.Ptr());
	timeState_.Set(kTeams, teams_.Ptr());
	timeState_.Set(kTeams + 4, teams_.bytes.data() + teams_.bytes.size());
	machine_.Set<void*>(kScene, fightScene_.Ptr());
	Request("Fight");
	machine_.Set<std::uint32_t>(kPending, 0);
	ResetFighters();
	engine_.battle = this;
	Battles().push_back(this);
	game_ = std::make_unique<sfxt::battle::GameBattle>(
		process.Addresses(),
		sfxt::battle::GameModules{engine_, process.Pads(), battleSound_, hud_, effects_, patches_, demoSkips_},
		[this](std::string_view line) { log.emplace_back(line); }, image);
}

FakeSfxt::~FakeSfxt() {
	game_.reset();
	Battles().erase(std::find(Battles().begin(), Battles().end(), this));
}

bool FakeSfxt::InFight() const {
	return machine_.Get<const void*>(kScene) == fightScene_.bytes.data();
}

void FakeSfxt::AttachTeamGauges(std::int32_t cap) {
	FakeProcess& process = FakeProcess::Get();
	const void* image = process.VtableImage();
	for (int t = 0; t < 2; ++t) {
		teamStatus_[t].Set(0, reinterpret_cast<std::uintptr_t>(Resolve(process.teamStatus.va, image)));
		teamStatus_[t].Set<std::int32_t>(sfxt::game::gauge::kCurrent, 0);
		teamStatus_[t].Set<std::int32_t>(sfxt::game::gauge::kCap, cap);
		teamComponents_[t][0] = {teamStatus_[t].Ptr(), nullptr};
		teamActor_[t].Set(0, reinterpret_cast<std::uintptr_t>(Resolve(process.teamActor.va, image)));
		teamActor_[t].Set<void*>(sfxt::game::actor_components::kVector, teamComponents_[t].data());
		teamActor_[t].Set<void*>(sfxt::game::actor_components::kVector + 4, teamComponents_[t].data() + 1);
		teamActor_[t].Set<void*>(sfxt::game::actor_components::kVector + 8, teamComponents_[t].data() + 1);
	}
	system_.actors.Set({fighter_[0].Ptr(), fighter_[1].Ptr(), soundActor_.Ptr(), cockpit_.Ptr(), teamActor_[0].Ptr(), teamActor_[1].Ptr()});
}

std::int32_t FakeSfxt::TeamGauge(int team) const {
	return teamStatus_[team].Get<std::int32_t>(sfxt::game::gauge::kCurrent);
}

void FakeSfxt::SetTeamGauge(int team, std::int32_t value) {
	teamStatus_[team].Set<std::int32_t>(sfxt::game::gauge::kCurrent, value);
}

void FakeSfxt::Request(const char* scene) {
	std::uint8_t* request = machine_.bytes.data() + kRequest;
	std::memset(request, 0, 0x1C);
	std::memcpy(request, scene, std::strlen(scene)); // the game's std::string: text inline at +0, size +0x10, capacity +0x14
	Write<std::uint32_t>(request + 0x10, static_cast<std::uint32_t>(std::strlen(scene)));
	Write<std::uint32_t>(request + 0x14, 15);
	machine_.Set<std::uint32_t>(kPending, 1);
}

bool FakeSfxt::Requested(const char* scene) const {
	return std::strncmp(reinterpret_cast<const char*>(machine_.bytes.data() + kRequest), scene, 16) == 0;
}

void FakeSfxt::ResetFighters() {
	for (int p = 0; p < 2; ++p) {
		fighter_[p].SetState(kHealth);
		fighter_[p].Set<std::int32_t>(kX, p ? 40 : -40);
		fighter_[p].Set<std::uint32_t>(kHitstun, 0);
		action_[p].Set<std::uint32_t>(kAttack, 0);
	}
}

int FakeSfxt::Update() {
	++updates;
	std::uint8_t* detail = InputDetail();
	if (machine_.Get<std::uint32_t>(kPending)) { // the scene machine switches before the substep
		machine_.Set<void*>(kScene, Requested("Fight") ? fightScene_.Ptr() : finishScene_.Ptr());
		machine_.Set<std::uint32_t>(kPending, 0);
	}
	std::memcpy(detail + kUsedPads, detail + kPads, 16); // the director's lag: last update's read is this one's
	FakeProcess::Get().ReadPads(detail);
	std::uint32_t& seed = FakeProcess::Get().Seed();
	seed = seed * 0x19660D + 0x3C6EF35F;
	const std::uint32_t random = seed >> 8;
	std::uint8_t* control = system_.control.bytes.data();
	const bool paused = Read<std::uint32_t>(control + kPause) != 0;
	if (paused) {
		const int freeze = match_.Get<int>(kFreeze) - 1;
		match_.Set<int>(kFreeze, freeze);
		if (freeze <= 0) Write<std::uint32_t>(control + kPause, 0);
	} else {
		Write<std::int32_t>(detail + kClock, Read<std::int32_t>(detail + kClock) + 1);
	}
	std::uint8_t* state = timeState_.bytes.data();
	if (InFight()) {
		if (!RoundRunning()) {
			const int intro = Read<int>(state + kIntro) + 1;
			Write<int>(state + kIntro, intro);
			if (intro >= kIntroFrames) match_.SetState(match_.State() | kRunning);
		} else if (!paused) {
			Fight(random);
		}
	} else {
		const int pause = Read<int>(state + kBreak) + 1;
		Write<int>(state + kBreak, pause);
		if (pause == kBreakFrames) {
			if (RoundsWon(0) == 2 || RoundsWon(1) == 2) // the match is over: the next one starts (winner stays)
				for (int side = 0; side < 2; ++side) teams_.Set<int>(side * kTeamSize + kRoundsWon, 0);
			RestartRound();
		}
	}
	return 0;
}

void FakeSfxt::Fight(std::uint32_t random) {
	std::uint8_t* detail = InputDetail();
	for (int p = 0; p < 2; ++p) {
		FakeFighter& self = fighter_[p];
		FakeFighter& other = fighter_[1 - p];
		const int toward = p ? -1 : 1;
		const int hitstun = self.Get<int>(kHitstun);
		if (hitstun > 0) {
			self.Set<int>(kHitstun, hitstun - 1);
			continue;
		}
		const std::uint32_t pad = Read<std::uint32_t>(detail + kUsedPads + 4 * static_cast<std::size_t>(p));
		int x = self.Get<int>(kX);
		const int gap = std::abs(x - other.Get<int>(kX));
		if ((pad & kForward) && gap > 10) x += 2 * toward;
		if (pad & kBack) x -= 2 * toward;
		self.Set<int>(kX, std::clamp(x, -100, 100));
		int attack = action_[p].Get<int>(kAttack);
		if ((pad & kPunch) && attack == 0) {
			attack = 6;
			input_.detail.SetState(input_.detail.State() + 1);
		}
		if (attack > 0 && --attack == 3 && gap <= 30) {
			const int voice = voice_[p].Get<int>(kVoice);
			const int damage = 6 + static_cast<int>((random >> (4 * p)) & 7) + voice % 3;
			other.SetState(static_cast<std::uint32_t>(std::max(0, static_cast<int>(other.State()) - damage)));
			other.Set<int>(kHitstun, 8);
			voice_[p].Set<int>(kVoice, voice + 1);
		}
		action_[p].Set<int>(kAttack, attack);
	}
	const int timer = timeState_.Get<int>(kTimer) + 1;
	timeState_.Set<int>(kTimer, timer);
	if (Health(0) == 0 || Health(1) == 0 || timer >= kRoundFrames) KnockOut();
}

void FakeSfxt::KnockOut() {
	if (Health(0) != Health(1)) {
		const int winner = Health(0) > Health(1) ? 0 : 1;
		teams_.Set<int>(winner * kTeamSize + kRoundsWon, RoundsWon(winner) + 1);
		// The match is counted at its last KO, as the game's counter moves a dozen frames before the result is final.
		if (RoundsWon(winner) == 2)
			for (int side = 0; side < 2; ++side) teams_.Set<int>(side * kTeamSize + kMatchesPlayed, MatchesPlayed(side) + 1);
	}
	match_.SetState(match_.State() & ~kRunning);
	Request("Finish");
	system_.control.Set<std::uint32_t>(kPause, 1);
	match_.Set<int>(kFreeze, 12);
	timeState_.Set<int>(kBreak, 0);
}

void FakeSfxt::RestartRound() {
	input_.detail.RoundRestart();
	for (FakeFighter& f : fighter_) f.RoundRestart();
	match_.RoundRestart();
	time_.RoundRestart();
	time_.SetState(time_.State() + 1);
	input_.detail.Set<std::int32_t>(kClock, 0);
	ResetFighters();
	for (std::size_t at : {kTimer, kIntro, kBreak}) timeState_.Set<int>(at, 0);
	Request("Fight");
}

} // namespace sfxt_test
