// The game's menu pads and who holds them (MenuPadHold.hxx).
#include "MenuPadHold.hxx"

#include <cstring>

namespace sfxt::game {

namespace {

MenuPadOwner s_owner;
// Held this frame by the owner, and still held after it let go until every button is up.
bool s_holding;

bool AllButtonsUp(const std::uint32_t* entries)
{
	for (int pad = 0; pad < kMenuPads; ++pad)
		if (entries[pad * kMenuPadEntryWords + 1]) return false;
	return true;
}

} // namespace

void SetMenuPadOwner(MenuPadOwner owner)
{
	s_owner = owner;
}

bool ApplyMenuPadHold(std::uint32_t* entries)
{
	const bool owned = s_owner && s_owner();
	s_holding = owned || (s_holding && !AllButtonsUp(entries));
	if (!s_holding) return false;
	for (int pad = 0; pad < kMenuPads; ++pad)
		std::memset(entries + pad * kMenuPadEntryWords + 1, 0, kMenuPadEntryBytes - 4);
	return true;
}

} // namespace sfxt::game
