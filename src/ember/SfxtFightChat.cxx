// Fight chat over a room's fight in SFxT (SfxtFightChat.hxx).
#include "ember/SfxtFightChat.hxx"

#include "battle/NetplayBattle.hxx"
#include "ember/SfxtOverlay.hxx"

#include "sf4e/sf4e__FightChat.hxx"

#include <atomic>

namespace sfxte::fightchat {

namespace {

// The pad's chord held this pad update (a quick line's View and direction). Written by the pad update, read by the
// battle's step.
std::atomic<bool> s_chordHeld{false};

} // namespace

sf4e::ui::FightChatSeat Seat(const sf4e::NetplayFacade::RuntimeSnapshot& snapshot, bool shellShown, sf4e::ui::MatchStripBox strip)
{
	sf4e::ui::FightChatSeat seat;
	seat.strip = strip;
	seat.fighting = seat.fighter = sf4e::netplay::Fighting(snapshot.session.match);
	seat.clear = !shellShown;
	seat.focused = overlay::GameWindowFocused();
	seat.open = sf4e::overlay::FightChat().Box().Open();
	return seat;
}

bool TakeMessage(UINT message, WPARAM w, LPARAM l, bool free)
{
	return sf4e::overlay::FightChat().TakeKey(message, w, l, free);
}

bool HoldsKeys()
{
	return sf4e::overlay::FightChat().Box().Open();
}

void Release()
{
	sf4e::overlay::FightChat().Box().Offer(0);
}

bool PadUpdate(const sf4e::NetplayFacade::RuntimeSnapshot& snapshot, bool fighting, bool menuHolds, unsigned pad)
{
	auto& chat = sf4e::overlay::FightChat();
	const bool open = chat.Box().Open();
	const bool live = fighting && snapshot.preferences.fightChat.QuickLinesOn();
	s_chordHeld = chat.SamplePad(live, menuHolds || open, pad).native != 0;
	return open;
}

std::uint16_t FightHold()
{
	return s_chordHeld ? sfxt::battle::kPadDirections : std::uint16_t{0};
}

unsigned TakeQuickLines()
{
	return sf4e::overlay::FightChat().TakeQuickLines();
}

} // namespace sfxte::fightchat
