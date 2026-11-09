#pragma once
// The room screen's view of one machine's room (RoomClient.hxx), and what the screen's actions ask of the room and of
// the sidecar. Pure, like the client: the lab and the unit tests run the same code the sidecar will.
#include "RoomClient.hxx"
#include "../ui/RoomView.hxx"

#include <cstdint>
#include <string>
#include <vector>

namespace sfxt::room {

// What the sidecar knows beside the room's lines.
struct Around {
	// The room's code once the host's bridge stored one, else its ticket; why it is a ticket ("" when it is a code).
	std::string code, codeNote;
	std::string netStatus;       // NetStatus: the bridge's last word
	std::string blocked;         // why rooms may not be made or joined now (expiry), "" when they may
	std::string warning;         // our server no longer serves this build (it still tries)
	std::string version;         // this game's room version, as the public list shows it
	std::string name;            // this player's, for the public list
	std::vector<ui::ListedRoom> rooms;
	bool listing = false;
	bool opening = false;        // a bridge runs for this machine but the room is not here yet
	std::string closed;          // why the last room ended for this machine, until another opens
};

// Ember's bands (LatencyMark.hxx); none for yourself, Measuring until the bridge has a round trip.
ui::PingBand PingBandOf(int rttMs, bool self);

// No client: the home (or the bridge coming up). A guest without the host's state yet: joining.
ui::TableView Present(const Client* client, const Around& around);

// What an action asks of the sidecar besides the room: open or leave a bridge, list rooms, (un)list this one.
struct Effect {
	enum class Kind { None, Host, Join, List, Leave, Publish, Close };
	Kind kind = Kind::None;
	// Join: the code or ticket. Publish: the bridge's `!public` words ("<version> <name>"), empty to unlist (I5).
	std::string text;
};
// The room's own asks go to `client` (when there is one); `random` draws a random stage when the host starts.
Effect Carry(Client* client, const ui::TableAction& action, const Around& around, std::uint32_t random);

} // namespace sfxt::room
