#include "HookSet.hxx"

#include <windows.h>

#include <detours/detours.h>

#include "CodePatch.hxx"
#include "CodeWrite.hxx"

namespace sfxt::game {

std::string Describe(const HookResult& result) {
	switch (result.status) {
	case HookStatus::Ok: return "ok";
	case HookStatus::AlreadyCommitted: return "committed already";
	case HookStatus::TargetMismatch: return result.hook + " is not the function or slot it was made for";
	case HookStatus::SlotWriteFailed: return result.hook + "'s slot could not be written (error " + std::to_string(result.detours) + ")";
	case HookStatus::AttachFailed: return result.hook + " could not be attached (Detours " + std::to_string(result.detours) + ")";
	case HookStatus::CommitFailed: return "the transaction failed at " + (result.hook.empty() ? std::string("?") : result.hook) + " (Detours " + std::to_string(result.detours) + ")";
	}
	return "?";
}

void HookSet::Attach(void** target, void* detour, const char* name, std::span<const short> expectedPrologue) {
	detours_.push_back({target, detour, name, expectedPrologue});
}

void HookSet::AttachSystem(void** target, void* detour, const char* name) {
	detours_.push_back({target, detour, name, {}, true});
}

void HookSet::AttachSlot(void** slot, void* detour, void** original, const char* name, void* expectedEntry) {
	slots_.push_back({slot, detour, original, name, expectedEntry});
}

HookResult HookSet::Verify() const {
	for (const Detour& d : detours_) {
		const bool found = d.system ? *d.target != nullptr
		                            : !d.prologue.empty() && PatternMatchesAt(d.prologue, static_cast<const std::uint8_t*>(*d.target));
		if (!found) return {HookStatus::TargetMismatch, d.name, 0};
	}
	for (const Slot& s : slots_) {
		if (*s.slot != s.expected) return {HookStatus::TargetMismatch, s.name, 0};
	}
	return {};
}

bool HookSet::WriteSlot(const Slot& slot, void* entry) const {
	return WriteCode(slot.slot, &entry, sizeof entry);
}

// Puts the first `count` slots back to what they held.
void HookSet::RestoreSlots(std::size_t count) {
	for (std::size_t i = 0; i < count; ++i) WriteSlot(slots_[i], slots_[i].expected);
}

HookResult HookSet::Commit() {
	if (committed_) return {HookStatus::AlreadyCommitted, {}, 0};
	if (HookResult verified = Verify(); !verified) return verified;

	// A slot is a plain pointer write that cannot fail half way in a way Detours would roll back, so they go first and
	// come back out if the transaction does not commit.
	for (std::size_t i = 0; i < slots_.size(); ++i) {
		if (!WriteSlot(slots_[i], slots_[i].detour)) {
			RestoreSlots(i);
			return {HookStatus::SlotWriteFailed, slots_[i].name, static_cast<long>(GetLastError())};
		}
		*slots_[i].original = slots_[i].expected;
	}

	DetourTransactionBegin();
	DetourUpdateThread(GetCurrentThread());
	for (Detour& d : detours_) {
		if (const LONG error = DetourAttach(d.target, d.detour); error != NO_ERROR) {
			DetourTransactionAbort();
			RestoreSlots(slots_.size());
			return {HookStatus::AttachFailed, d.name, error};
		}
	}
	PVOID* failed = nullptr;
	if (const LONG error = DetourTransactionCommitEx(&failed); error != NO_ERROR) {
		RestoreSlots(slots_.size());
		std::string name;
		for (const Detour& d : detours_) {
			if (static_cast<void**>(failed) == d.target) name = d.name;
		}
		return {HookStatus::CommitFailed, name, error};
	}
	committed_ = true;
	return {};
}

void HookSet::DetachAll() {
	if (!committed_) return;
	DetourTransactionBegin();
	DetourUpdateThread(GetCurrentThread());
	for (Detour& d : detours_) DetourDetach(d.target, d.detour);
	DetourTransactionCommit();
	RestoreSlots(slots_.size());
	committed_ = false;
}

} // namespace sfxt::game
