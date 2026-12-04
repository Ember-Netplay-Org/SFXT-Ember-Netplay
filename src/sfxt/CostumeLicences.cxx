// Every costume the game data has, offered in the game's menus (CostumeLicences.hxx): the map walk and the fill's hook.
#include "CostumeLicences.hxx"

#include <windows.h>

#include "Sfxt.hxx"
#include "../game/HookSet.hxx"

namespace sfxt::costumes {

namespace {

// The first node in order under `node` (down its left links to the head's); null where a link is null.
FlagNode* Leftmost(FlagNode* node)
{
	while (node && node->left && !node->left->isHead) node = node->left;
	return node && node->left ? node : nullptr;
}

} // namespace

int AuthorizeEveryCostume(CostumeFlags& flags)
{
	FlagNode* const head = flags.head;
	if (!head || !head->isHead || !head->parent || flags.size > kMaxNodes) return -1;
	if (head->parent->isHead) return 0; // empty: the head is its own root
	// In order without a stack: a right child's leftmost next, else up to the first ancestor the node is left of; the
	// root's parent is the head, where it ends.
	int changed = 0;
	std::size_t seen = 0;
	for (FlagNode* node = Leftmost(head->parent); node != head;) {
		if (!node || !node->right || ++seen > flags.size) return -1;
		const std::uint16_t widened = WithEveryCostume(node->flags);
		changed += widened != node->flags;
		node->flags = widened;
		if (!node->right->isHead) {
			node = Leftmost(node->right);
			continue;
		}
		FlagNode* parent = node->parent;
		while (parent && parent != head && node == parent->right) {
			node = parent;
			parent = parent->parent;
		}
		node = parent;
	}
	return changed;
}

namespace {

using FillFn = int(__stdcall*)(CostumeFlags* flags);
FillFn g_fill;

// The fill, then every costume the data has authorized: each time the game fills the words anew.
int __stdcall FillHook(CostumeFlags* flags)
{
	const int result = g_fill(flags);
	const int changed = flags ? AuthorizeEveryCostume(*flags) : -1;
	if (changed < 0) Log("sidecar: costumes: the costume flags are not the map they should be: the menus keep the game's licences");
	else Log("sidecar: costumes: every costume in the data offered (%d of %u fighters widened)", changed, static_cast<unsigned>(flags->size));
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
