// FlowState (src/game/battle/FlowState.hxx) over a synthetic Battle Flow scene machine: a frame saved in Fight and
// restored after a KO switched the machine to Finish (back to Fight the machine's own way, then the saved switch request
// written back), frames saved outside Fight refused, a switch that does not take, a request held on the heap left live,
// and the round-running bit.

#include <cstring>
#include <memory>
#include <string_view>

#include "FakeBattle.hxx"
#include "game/battle/FlowState.hxx"

using namespace sfxt_test;

namespace {

constexpr std::size_t kScene = 0x20, kPending = 0x38, kRequest = 0x74;

// The game's std::string in place: the text inline at +0 while the capacity (+0x14) is 15, its size at +0x10.
void PutName(FakeObject<0x100>& machine, std::string_view name) {
	std::uint8_t text[16] = {};
	std::memcpy(text, name.data(), name.size());
	std::memcpy(machine.bytes.data() + kRequest, text, sizeof text);
	machine.Set<std::uint32_t>(kRequest + 0x10, static_cast<std::uint32_t>(name.size()));
	machine.Set<std::uint32_t>(kRequest + 0x14, 15u);
}
// The same string with its text on the heap: capacity past 15, the buffer's address in the first word.
void PutHeapName(FakeObject<0x100>& machine, char* buffer, std::string_view name) {
	std::memcpy(buffer, name.data(), name.size());
	buffer[name.size()] = 0;
	std::memcpy(machine.bytes.data() + kRequest, &buffer, sizeof buffer);
	machine.Set<std::uint32_t>(kRequest + 0x10, static_cast<std::uint32_t>(name.size()));
	machine.Set<std::uint32_t>(kRequest + 0x14, 31u);
}
std::string_view NameOf(const FakeObject<0x100>& machine) {
	if (machine.Get<std::uint32_t>(kRequest + 0x14) > 15u) return machine.Get<const char*>(kRequest); // on the heap
	return reinterpret_cast<const char*>(machine.bytes.data() + kRequest);
}

struct Battle;

// The scene machine's exit and enter: enter makes the requested scene current, as the game's does.
struct Engine final : EngineCalls {
	Battle* battle = nullptr;
	int exits = 0, enters = 0;
	bool switchTakes = true;
	std::uint8_t* ActionComponent(void*) override { return nullptr; }
	std::uint8_t* VoiceComponent(void*) override { return nullptr; }
	std::uint8_t* TimeState(void*) override { return nullptr; }
	const std::uint8_t* ReplayRecorder() override { return nullptr; }
	void ExitScene(std::uint8_t*) override { ++exits; }
	void EnterScene(std::uint8_t* machine) override;
};

struct Battle {
	FakeVtables image;
	BattleAddresses a;
	FakeSystem system;
	FakeObject<0x100> machine, fight, finish;
	FakeObject<0x200> match;
	Engine engine;

	Battle() {
		a.flow.fightScene = image.Add({nullptr});
		a.objects.matchDirector = image.Add({nullptr});
		fight.SetVtable(a.flow.fightScene, image);
		finish.SetVtable(image.Add({nullptr}), image);
		match.SetVtable(a.objects.matchDirector, image);
		system.directors.Set({match.Ptr()});
		system.SetMachine(machine.Ptr());
		machine.Set(kScene, fight.Ptr());
		PutName(machine, "Fight");
		engine.battle = this;
	}
	BattleSystem View() { return system.View(a, image); }
	void Ko() { // the KO frame requests Finish, the next one switches to it
		machine.Set<std::uint32_t>(kPending, 1);
		PutName(machine, "Finish");
		machine.Set(kScene, finish.Ptr());
	}
};

void Engine::EnterScene(std::uint8_t* machine) {
	++enters;
	if (switchTakes && NameOf(battle->machine) == "Fight") battle->machine.Set(kScene, battle->fight.Ptr());
	(void)machine;
}

void ARestoreAcrossAKoReturnsToFight() {
	auto b = std::make_unique<Battle>();
	FlowState flow(b->engine);
	CHECK(flow.Bind(b->View(), 4) == FlowBind::Bound);
	CHECK(flow.InFight());
	flow.Save(0);                                  // in Fight, nothing pending
	b->machine.Set<std::uint32_t>(kPending, 1);    // the KO frame: Finish requested, still in Fight
	PutName(b->machine, "Finish");
	flow.Save(1);
	b->Ko();
	CHECK(!flow.InFight());

	CHECK(flow.BeforeRestore(1) == FlowRestore::Restored);
	CHECK(flow.InFight());
	CHECK_EQ(b->engine.exits, 1);
	CHECK_EQ(b->engine.enters, 1);
	CHECK(flow.Restore(1));
	CHECK_EQ(b->machine.Get<std::uint32_t>(kPending), 1u); // the saved request comes back with the frame
	CHECK(NameOf(b->machine) == "Finish");

	CHECK(flow.BeforeRestore(0) == FlowRestore::Restored); // already in Fight: no switch
	CHECK_EQ(b->engine.enters, 1);
	CHECK(flow.Restore(0));
	CHECK_EQ(b->machine.Get<std::uint32_t>(kPending), 0u);
	CHECK(NameOf(b->machine) == "Fight");
}

void FramesOutsideFightAreRefused() {
	auto b = std::make_unique<Battle>();
	FlowState flow(b->engine);
	CHECK(flow.Bind(b->View(), 2) == FlowBind::Bound);
	CHECK(flow.BeforeRestore(0) == FlowRestore::NotSaved);
	b->Ko();
	flow.Save(0);
	CHECK(flow.BeforeRestore(0) == FlowRestore::NotAFightFrame);
	CHECK_EQ(b->engine.enters, 0);
}

void NoFightRequestSeenOrASwitchThatDoesNotTake() {
	auto b = std::make_unique<Battle>();
	FlowState flow(b->engine);
	CHECK(flow.Bind(b->View(), 2) == FlowBind::Bound);
	b->machine.Set<std::uint32_t>(kPending, 1); // every Fight save had a switch pending: no Fight request seen
	flow.Save(0);
	b->Ko();
	CHECK(flow.BeforeRestore(0) == FlowRestore::NoFightScene);

	auto c = std::make_unique<Battle>();
	FlowState other(c->engine);
	CHECK(other.Bind(c->View(), 2) == FlowBind::Bound);
	other.Save(0);
	c->Ko();
	c->engine.switchTakes = false;
	CHECK(other.BeforeRestore(0) == FlowRestore::SwitchFailed);
	CHECK(*Describe(FlowRestore::SwitchFailed) != '\0');
}

// The same request held on the heap (capacity past 15): the live string already says it, so nothing is written and the
// restore holds (the Fight scene's request is such a string in the game).
void AHeapRequestWithTheSavedTextStands() {
	auto b = std::make_unique<Battle>();
	static char heapText[32];
	PutHeapName(b->machine, heapText, "Battle Flow Main Fight Scene");
	FlowState flow(b->engine);
	CHECK(flow.Bind(b->View(), 1) == FlowBind::Bound);
	flow.Save(0);
	b->machine.Set<std::uint32_t>(kPending, 1);
	CHECK(flow.Restore(0));
	CHECK_EQ(b->machine.Get<std::uint32_t>(kPending), 0u);
	CHECK_EQ(b->machine.Get<std::uint32_t>(kRequest + 0x14), 31u);
}

// E15: a request longer than 15 characters ("RoundDoubleKODemo") moves the live string to the heap for the rest of the
// battle. A restore puts the saved text into that heap buffer (never the saved bytes, which may hold a pointer), and a
// load across the next KO still switches back to Fight.
void AfterADoubleKoTheHeapRequestTakesTheSavedText() {
	auto b = std::make_unique<Battle>();
	FlowState flow(b->engine);
	CHECK(flow.Bind(b->View(), 2) == FlowBind::Bound);
	static char heapText[32];
	PutHeapName(b->machine, heapText, "RoundDoubleKODemo");
	PutHeapName(b->machine, heapText, "Fight"); // the next round's Fight, the string still on the heap
	flow.Save(0);
	b->Ko();                                    // the next KO: Finish, out of Fight
	PutHeapName(b->machine, heapText, "RoundDoubleKODemo");
	CHECK(!flow.InFight());
	CHECK(flow.BeforeRestore(0) == FlowRestore::Restored);
	CHECK(flow.InFight());
	CHECK(flow.Restore(0));
	CHECK(NameOf(b->machine) == "Fight");
	CHECK_EQ(b->machine.Get<std::uint32_t>(kRequest + 0x10), 5u);
	CHECK_EQ(b->machine.Get<std::uint32_t>(kRequest + 0x14), 31u);
	CHECK(b->machine.Get<char*>(kRequest) == heapText); // the live string keeps its own buffer
}

void RoundRunningIsTheMatchDirectorsBit() {
	auto b = std::make_unique<Battle>();
	FlowState flow(b->engine);
	CHECK(flow.Bind(b->View(), 1) == FlowBind::Bound);
	CHECK(!flow.RoundRunning());
	b->match.Set<std::uint32_t>(0x9C, 0x10000);
	CHECK(flow.RoundRunning());
	b->system.directors.Set({});
	CHECK(flow.Bind(b->View(), 1) == FlowBind::NoMatchDirector);
	b->system.SetMachine(nullptr);
	CHECK(flow.Bind(b->View(), 1) == FlowBind::NoMachine);
}

} // namespace

int main() {
	ARestoreAcrossAKoReturnsToFight();
	FramesOutsideFightAreRefused();
	NoFightRequestSeenOrASwitchThatDoesNotTake();
	AHeapRequestWithTheSavedTextStands();
	AfterADoubleKoTheHeapRequestTakesTheSavedText();
	RoundRunningIsTheMatchDirectorsBit();
	return 0;
}
