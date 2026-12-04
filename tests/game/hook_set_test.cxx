// HookSet (src/game/HookSet.hxx) over functions written into synthetic executable memory: a hook is verified before
// anything is attached, one wrong target leaves every other hook alone and is named, and a good set installs in one
// transaction and comes out again.

#include "game/HookSet.hxx"

#include "FakeImage.hxx"
#include "test_support.hxx"

using namespace sfxt::game;
using sfxt_test::ExecMemory;

namespace {

// cdecl int f(): push ebp; mov ebp, esp; mov eax, <value>; pop ebp; ret
void PutReturning(ExecMemory& memory, std::size_t at, std::uint8_t value) {
	memory.Put(at, {0x55, 0x8B, 0xEC, 0xB8, value, 0x00, 0x00, 0x00, 0x5D, 0xC3});
}
const short kReturningPrologue[] = {0x55, 0x8B, 0xEC, 0xB8, -1, 0x00, 0x00, 0x00};

using Fn = int(__cdecl*)();
int Call(const ExecMemory& memory, std::size_t at) {
	return reinterpret_cast<Fn>(memory.At(at))();
}

void* g_firstOriginal;
void* g_secondOriginal;
int __cdecl FirstDetour() { return 1000 + reinterpret_cast<Fn>(g_firstOriginal)(); }
int __cdecl SecondDetour() { return 2000 + reinterpret_cast<Fn>(g_secondOriginal)(); }

struct Rig {
	ExecMemory memory{0x1000};
	Rig() {
		PutReturning(memory, 0x100, 7);
		PutReturning(memory, 0x200, 9);
		g_firstOriginal = memory.At(0x100);
		g_secondOriginal = memory.At(0x200);
	}
};

void AWrongPrologueNamesTheHookAndAttachesNothing() {
	Rig rig;
	HookSet hooks;
	hooks.Attach(&g_firstOriginal, reinterpret_cast<void*>(&FirstDetour), "first", kReturningPrologue);
	const short wrong[] = {0x55, 0x8B, 0xEC, 0xB8, -1, 0x00, 0x00, 0x01};
	hooks.Attach(&g_secondOriginal, reinterpret_cast<void*>(&SecondDetour), "second", wrong);
	const HookResult result = hooks.Commit();
	CHECK(!result);
	CHECK(result.status == HookStatus::TargetMismatch);
	CHECK_EQ(result.hook, std::string("second"));
	CHECK(!hooks.Committed());
	CHECK_EQ(Call(rig.memory, 0x100), 7); // the good one was not attached either
	CHECK_EQ(Call(rig.memory, 0x200), 9);
	CHECK(g_firstOriginal == rig.memory.At(0x100)); // and no trampoline replaced the target pointer
}

void EveryHookNeedsAPrologue() {
	Rig rig;
	HookSet hooks;
	hooks.Attach(&g_firstOriginal, reinterpret_cast<void*>(&FirstDetour), "bare", {});
	const HookResult result = hooks.Commit();
	CHECK(result.status == HookStatus::TargetMismatch);
	CHECK_EQ(result.hook, std::string("bare"));
	CHECK_EQ(Call(rig.memory, 0x100), 7);
}

void AWrongSlotEntryNamesTheSlotAndChangesNothing() {
	Rig rig;
	void* table[2] = {rig.memory.At(0x100), rig.memory.At(0x200)};
	void* original = nullptr;
	HookSet hooks;
	hooks.Attach(&g_firstOriginal, reinterpret_cast<void*>(&FirstDetour), "first", kReturningPrologue);
	hooks.AttachSlot(&table[1], reinterpret_cast<void*>(&SecondDetour), &original, "table slot", rig.memory.At(0x300));
	const HookResult result = hooks.Commit();
	CHECK(result.status == HookStatus::TargetMismatch);
	CHECK_EQ(result.hook, std::string("table slot"));
	CHECK(table[1] == rig.memory.At(0x200));
	CHECK(original == nullptr);
	CHECK_EQ(Call(rig.memory, 0x100), 7);
}

void AGoodSetInstallsTogetherAndComesOut() {
	Rig rig;
	void* table[2] = {rig.memory.At(0x100), rig.memory.At(0x200)};
	void* slotOriginal = nullptr;
	HookSet hooks;
	hooks.Attach(&g_firstOriginal, reinterpret_cast<void*>(&FirstDetour), "first", kReturningPrologue);
	hooks.AttachSlot(&table[1], reinterpret_cast<void*>(&SecondDetour), &slotOriginal, "table slot", rig.memory.At(0x200));
	const HookResult result = hooks.Commit();
	CHECK(result);
	CHECK(result.hook.empty());
	CHECK(hooks.Committed());
	CHECK_EQ(Call(rig.memory, 0x100), 1007);      // the detour, and through its trampoline the original
	CHECK(table[1] == reinterpret_cast<void*>(&SecondDetour));
	CHECK(slotOriginal == rig.memory.At(0x200));
	CHECK(hooks.Commit().status == HookStatus::AlreadyCommitted);
	hooks.DetachAll();
	CHECK(!hooks.Committed());
	CHECK_EQ(Call(rig.memory, 0x100), 7);
	CHECK(table[1] == rig.memory.At(0x200));
}

void DestroyingTheSetUninstalls() {
	Rig rig;
	{
		HookSet hooks;
		hooks.Attach(&g_firstOriginal, reinterpret_cast<void*>(&FirstDetour), "first", kReturningPrologue);
		CHECK(hooks.Commit());
		CHECK_EQ(Call(rig.memory, 0x100), 1007);
	}
	CHECK_EQ(Call(rig.memory, 0x100), 7);
}

// Detours refuses a function that ends before it holds the five bytes a jump needs (here a ret with other code right after
// it): the transaction is aborted, so the hook that was fine before it is not left attached, and the refusal is named.
void ARefusedAttachRollsTheWholeTransactionBack() {
	Rig rig;
	rig.memory.Put(0x300, {0xC3, 0x55, 0x8B, 0xEC, 0x5D, 0xC3});
	void* tooShort = rig.memory.At(0x300);
	const short ret[] = {0xC3};
	HookSet hooks;
	hooks.Attach(&g_firstOriginal, reinterpret_cast<void*>(&FirstDetour), "first", kReturningPrologue);
	hooks.Attach(&tooShort, reinterpret_cast<void*>(&SecondDetour), "too short", ret);
	const HookResult result = hooks.Commit();
	CHECK(!result);
	CHECK_EQ(result.hook, std::string("too short"));
	CHECK(result.status == HookStatus::AttachFailed || result.status == HookStatus::CommitFailed);
	CHECK(result.detours != 0);
	CHECK(!hooks.Committed());
	CHECK_EQ(Call(rig.memory, 0x100), 7);
	CHECK(g_firstOriginal == rig.memory.At(0x100)); // no trampoline left in a target
	CHECK(tooShort == rig.memory.At(0x300));
}

// A system function (an export, a device's method) is checked only to have been found: its bytes are not the game's.
void ASystemFunctionNeedsOnlyToBeFound() {
	Rig rig;
	{
		HookSet hooks;
		hooks.AttachSystem(&g_firstOriginal, reinterpret_cast<void*>(&FirstDetour), "found");
		const HookResult result = hooks.Commit();
		CHECK(static_cast<bool>(result));
		CHECK_EQ(Describe(result), std::string("ok"));
		CHECK_EQ(Call(rig.memory, 0x100), 1007);
	}
	CHECK_EQ(Call(rig.memory, 0x100), 7);
	void* missing = nullptr;
	HookSet hooks;
	hooks.Attach(&g_firstOriginal, reinterpret_cast<void*>(&FirstDetour), "first", kReturningPrologue);
	hooks.AttachSystem(&missing, reinterpret_cast<void*>(&SecondDetour), "Missing");
	const HookResult result = hooks.Commit();
	CHECK(result.status == HookStatus::TargetMismatch);
	CHECK_EQ(result.hook, std::string("Missing"));
	CHECK_EQ(Describe(result), std::string("Missing is not the function or slot it was made for"));
	CHECK_EQ(Call(rig.memory, 0x100), 7); // nothing attached
}

} // namespace

int main() {
	AWrongPrologueNamesTheHookAndAttachesNothing();
	EveryHookNeedsAPrologue();
	AWrongSlotEntryNamesTheSlotAndChangesNothing();
	AGoodSetInstallsTogetherAndComesOut();
	DestroyingTheSetUninstalls();
	ARefusedAttachRollsTheWholeTransactionBack();
	ASystemFunctionNeedsOnlyToBeFound();
	std::puts("hook_set_test: ok");
	return 0;
}
