#pragma once

// The sound module's addresses that BattleAddresses.inc does not carry yet: what the voices and the stub callbacks call,
// and the voice test the sidecar patched. They are OnlineBuild's sound and voice columns (src/sfxt/OnlineBuild.cxx, BETA13
// notes there, found in the Community Fix v1.1 database) and exist for the Community exe only; every one is 0 for Steam,
// which keeps its voices out of the simulation (BattleSound::Voices). When BattleAddresses.inc takes these rows, this file
// goes and the fields move into BattleAddresses. VAs are at the preferred base. Includes: BattleAddresses.hxx.

#include <cstddef>
#include <cstdint>
#include <span>

#include "../BattleAddresses.hxx"

namespace sfxt::game {

struct SoundExtraAddresses {
	// The stub callbacks: the member binder's invoke (what a SetCallback functor carries), the voice chain callback and the
	// voice's own Pan/PDR_EFX tail it is cut to, and the two effect Pans: the only callbacks Sync runs on a real sound.
	std::uintptr_t binderInvoke = 0, voiceChainCallback = 0, voiceCallback = 0, effectCallback = 0, effectTrackedCallback = 0;
	// The voice chain's calls: the voice event (stdcall component, event, flag), a component's owner, the owner's partner,
	// and the shared_ptr release the chain's parts end with.
	std::uintptr_t voiceEvent = 0, voiceOwner = 0, voicePartner = 0, sharedRelease = 0;
	// Where the CRI player keeps its start time in ms (0: not verified for the build, a start time is never written).
	std::size_t criStartMs = 0;
	// The voice human test in the voice lines' gate (`test eax, eax` made `shr eax, 1`): empty pattern = none.
	std::span<const short> voiceHumanPattern;
	std::size_t voiceHumanOffset = 0;
	std::span<const std::uint8_t> voiceHumanBytes;

	bool HasCallbacks() const { return binderInvoke != 0; }
	bool HasVoices() const { return voiceEvent != 0 && voiceOwner != 0 && voicePartner != 0 && sharedRelease != 0; }
};

const SoundExtraAddresses& SoundExtraAddressesFor(ExeBuild build);

} // namespace sfxt::game
