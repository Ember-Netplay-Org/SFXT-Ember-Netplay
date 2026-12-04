// Every costume the game data has, offered in the game's menus (CostumeLicences.hxx): the words widened and the fill's hook.
#include "CostumeLicences.hxx"

#include <windows.h>

#include "Sfxt.hxx"
#include "../game/HookSet.hxx"

namespace sfxt::costumes {

std::optional<int> AuthorizeEveryCostume(std::uintptr_t flags)
{
	const game::MemoryReader& memory = game::ProcessMemory();
	const auto head = memory.Get<std::uint32_t>(flags + kFlagsHead), size = memory.Get<std::uint32_t>(flags + kFlagsSize);
	if (!head || !*head || !size || *size > kMaxNodes) return std::nullopt;
	const auto nodes = game::msvc::MapNodes(memory, *head, kNodeIsNil, kMaxNodes);
	if (!nodes || nodes->size() != *size) return std::nullopt;
	std::vector<std::uint16_t> words;
	for (const std::uintptr_t node : *nodes) {
		const auto word = memory.Get<std::uint16_t>(node + kNodeFlags);
		if (!word) return std::nullopt;
		words.push_back(*word);
	}
	// The whole map read as one: now the words.
	int changed = 0;
	for (std::size_t i = 0; i < nodes->size(); ++i) {
		const std::uint16_t widened = WithEveryCostume(words[i]);
		if (widened == words[i]) continue;
		*reinterpret_cast<std::uint16_t*>((*nodes)[i] + kNodeFlags) = widened;
		++changed;
	}
	return changed;
}

namespace {

using FillFn = int(__stdcall*)(void* flags);
FillFn g_fill;

// The fill, then every costume the data has authorized: each time the game fills the words anew.
int __stdcall FillHook(void* flags)
{
	const int result = g_fill(flags);
	if (const std::optional<int> changed = AuthorizeEveryCostume(reinterpret_cast<std::uintptr_t>(flags)))
		Log("sidecar: costumes: every costume in the data offered (%d fighters widened)", *changed);
	else
		Log("sidecar: costumes: the costume flags do not read as the game's map: the menus keep the game's licences");
	return result;
}

} // namespace

void Apply(const game::PortAddresses::Costumes& sites)
{
	if (!sites.authorizedFill.Present()) return Log("sidecar: costumes: not ported to this build");
	// The fill runs from the game's own code after its entry point (the DLC manager's construction, C 0x7E0050); this
	// runs in the sidecar's DllMain, before it (ConsoleColours.cxx says why on both load paths).
	static game::HookSet hooks;
	g_fill = reinterpret_cast<FillFn>(Rebase(sites.authorizedFill.va));
	hooks.Attach(reinterpret_cast<void**>(&g_fill), reinterpret_cast<void*>(&FillHook), "costumes.authorizedFill",
		sites.authorizedFill.prologue);
	if (const game::HookResult hooked = hooks.Commit(); !hooked)
		Log("sidecar: costumes: the fill's hook did not go in (%s): the menus keep the game's licences", game::Describe(hooked).c_str());
}

} // namespace sfxt::costumes
