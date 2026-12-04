#pragma once

// Every detour and vftable-slot hook of the sidecar, collected from the modules, verified, and installed together
// (docs/design/EMBER_ROLLBACK_CORE.md sections 4.11 and 5.2): the rollback core's, the game menus', the port base's, the
// overlay's. Commit checks every target first (a detour of the game's code must start with its expected prologue, a slot
// must hold its expected entry, a system function must have been found), so a wrong build or an exe somebody else patched
// changes nothing, then writes the slots and attaches every detour in ONE Detours transaction. If anything fails, nothing
// stays hooked and the result names the first hook that did. Includes: Windows and Detours only.
//
// Commit runs once, at process start, after the port base's own transaction; DetourUpdateThread names the calling thread
// alone, as the sidecar always did, so no other thread may run the hooked code meanwhile.

#include <span>
#include <string>
#include <vector>

namespace sfxt::game {

enum class HookStatus {
	Ok,
	AlreadyCommitted,
	TargetMismatch,   // the function does not start with its expected prologue (or no prologue was given), a slot's entry is not the expected one, or a system function was not found
	SlotWriteFailed,  // the vftable page could not be made writable
	AttachFailed,     // DetourAttach refused the target
	CommitFailed      // the transaction failed: nothing is hooked; `hook` names the target Detours could not patch
};

struct HookResult {
	HookStatus status = HookStatus::Ok;
	std::string hook;    // the name of the first failing hook, empty on success
	long detours = 0;    // Detours' error code for AttachFailed and CommitFailed
	explicit operator bool() const { return status == HookStatus::Ok; }
};
// What a result says, for a log line: "ok", or why and where ("menu.flowRow does not start with its expected bytes").
std::string Describe(const HookResult& result);

class HookSet {
public:
	HookSet() = default;
	HookSet(const HookSet&) = delete;
	HookSet& operator=(const HookSet&) = delete;
	~HookSet() { DetachAll(); }

	// *target is the function's address; Commit turns it into the trampoline that runs the original. `expectedPrologue`
	// (-1: any byte) must outlive Commit; an empty one is a mismatch, every hook is verified.
	void Attach(void** target, void* detour, const char* name, std::span<const short> expectedPrologue);

	// A function of Windows or of a driver (an export, a COM object's method): *target as found, null when it was not. Its
	// first bytes are the system's, not the game's, so nothing but its presence is verified.
	void AttachSystem(void** target, void* detour, const char* name);

	// *slot is the address of a vftable entry, which must hold expectedEntry; Commit stores the detour there and the old
	// entry in *original.
	void AttachSlot(void** slot, void* detour, void** original, const char* name, void* expectedEntry);

	HookResult Commit();
	// Puts every hook back (the destructor does): detours detached in one transaction, slots restored.
	void DetachAll();
	bool Committed() const { return committed_; }
	// The hooks collected (detours and slots).
	std::size_t Size() const { return detours_.size() + slots_.size(); }

private:
	struct Detour {
		void** target;
		void* detour;
		std::string name;
		std::span<const short> prologue;
		bool system = false; // AttachSystem's: no prologue to check
	};
	struct Slot {
		void** slot;
		void* detour;
		void** original;
		std::string name;
		void* expected;
	};

	HookResult Verify() const;
	bool WriteSlot(const Slot& slot, void* entry) const;
	void RestoreSlots(std::size_t count);

	std::vector<Detour> detours_;
	std::vector<Slot> slots_;
	bool committed_ = false;
};

} // namespace sfxt::game
