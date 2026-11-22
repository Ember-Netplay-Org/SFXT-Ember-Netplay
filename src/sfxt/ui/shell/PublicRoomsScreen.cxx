// Public rooms (ROOM_CONNECT_UX §5.3.4): the bridge's own list (`sfxt-bridge list`), a card per room, Select joins it.
// The list says no mode and no ping (ui::ListedRoom), so the cards show neither.
#include "SfxtShell.hxx"

#include <vector>

namespace sfxt::shell {
namespace kit = sf4e::ui;

std::vector<kit::MenuEntry> PublicRoomRows(const std::vector<RoomCard>& cards, bool listing, bool canJoin) {
	std::vector<kit::MenuEntry> rows;
	for (const RoomCard& card : cards) {
		const std::string seats = std::to_string(card.players) + "/" + std::to_string(card.capacity);
		const std::string detail = !card.joinable ? card.lockNote
		                           : card.full    ? "Full: " + seats + ". Refresh and try again once a seat opens."
		                                          : "Join " + card.name + "'s room at once.";
		auto e = kit::Row("room-" + card.code, card.name + "'s room", detail, canJoin && card.joinable);
		e.value = seats;
		e.userText = true;
		e.hint = "Join";
		rows.push_back(std::move(e));
	}
	rows.push_back(kit::Row("refresh", "Refresh", listing ? "Fetching the list\xE2\x80\xA6" : "Ask the bridge for the list again.", !listing));
	return rows;
}

void Shell::PublicRoomsScreen(const Model& m, bool input, Effects& out) {
	if (lastScreen_ != kPublic && input) Lifecycle(m, {ui::NativeAction::Kind::Browse}, out);
	const std::string blocked = EntryBlocker(m.in);
	const std::vector<RoomCard> cards = BuildRoomCards(m.in.rooms, m.in.version, native::DataAdvice(m.in.dataTarget, m.in.dataUpdate));
	const std::vector<kit::MenuEntry> rows = PublicRoomRows(cards, m.in.listing, blocked.empty() && !m.client);
	for (const RoomCard& card : cards) kit::NoteUserText(card.name);
	std::string status;
	kit::Tone tone = kit::Tone::Neutral;
	if (!notice_.empty()) {
		status = notice_;
		tone = kit::Tone::Error;
	} else if (!blocked.empty()) {
		status = blocked;
		tone = kit::Tone::Pending;
	} else if (m.in.listing) {
		status = "Fetching rooms\xE2\x80\xA6";
	} else if (cards.empty()) {
		status = "No public rooms right now. Create one, or Refresh.";
	}
	menu_.eyebrow = "Online play";
	const kit::MenuAction a = menu_.Draw("Public rooms", rows, status.c_str(), {}, 1, {}, {}, false, 100, tone);
	if (!input || Closed(m, a, out) || a.kind != kit::MenuAction::Activate) return;
	if (a.id == "refresh") {
		Lifecycle(m, {ui::NativeAction::Kind::Browse}, out);
	} else if (a.id.rfind("room-", 0) == 0) {
		const std::size_t before = out.size();
		joinDraft_ = a.id.substr(5);
		Lifecycle(m, {ui::NativeAction::Kind::Join, joinDraft_}, out);
		// Join's connect line follows the bridge to the host; the board takes over once the host's state comes.
		if (out.size() != before) menu_.navigation.Replace(kJoin);
	}
}

} // namespace sfxt::shell
