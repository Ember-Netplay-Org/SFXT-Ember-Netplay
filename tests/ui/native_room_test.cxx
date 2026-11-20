// The native room's model (BUILD_PLAN UI1, NativeRoom.cxx): the Online home, joining and the room, its member list
// (seat order, at most six, ping bands, the host mark) and what each action asks the sidecar to do.
#include "NativeRoom.hxx"
#include "test_support.hxx"

#include <cstring>
#include <string>
#include <vector>

using namespace sfxt;
using native::Effect;
using native::Inputs;
using native::Origin;
using ui::NativeAction;
using ui::NativePhase;
using ui::PingBand;

namespace {

EmberNetMember Member(int seat, int gen, const char* name, int rttMs, bool up = true) {
	EmberNetMember m{};
	m.seat = seat;
	m.gen = gen;
	m.up = up ? 1 : 0;
	m.rttMs = rttMs;
	strncpy_s(m.name, name, _TRUNCATE);
	return m;
}

Inputs Seated(int self, std::vector<EmberNetMember> members) {
	Inputs in;
	in.seated = true;
	in.self = Member(self, 1, "Me", native::kRttUnknown);
	in.members = std::move(members);
	in.ticket = "7K3M0X1RT9PZ";
	in.version = "1-0badf00d";
	return in;
}

void HomeBeforeAnyRoom() {
	native::Room room;
	Inputs in;
	const ui::NativeRoomView v = room.View(in);
	CHECK(v.phase == NativePhase::Home);
	CHECK(v.canOpen);
	CHECK(!v.canLeave);
	CHECK(v.members.empty());
	CHECK(v.hint.empty());
	CHECK(v.code.empty());
	// Expiry blocks Host and Join, and says why; nothing is spawned.
	in.blocked = "This test build expired";
	CHECK(!room.View(in).canOpen);
	CHECK_EQ(room.View(in).status, std::string("This test build expired"));
	CHECK(room.Apply({NativeAction::Kind::Host}, in).kind == Effect::Kind::None);
	CHECK(room.Apply({NativeAction::Kind::Join, "ABCD1234EFGH"}, in).kind == Effect::Kind::None);
	CHECK(room.View(in).phase == NativePhase::Home);
}

void HostThenSeated() {
	native::Room room;
	Inputs in;
	in.netStatus = "room open";
	CHECK(room.Apply({NativeAction::Kind::Host}, in).kind == Effect::Kind::Host);
	// A second Host while the room is opening asks for nothing: one room at a time.
	CHECK(room.Apply({NativeAction::Kind::Host}, in).kind == Effect::Kind::None);
	ui::NativeRoomView v = room.View(in);
	CHECK(v.phase == NativePhase::Joining);
	CHECK(v.isHost);
	CHECK(v.canLeave);
	CHECK_EQ(v.status, std::string("Opening your room (room open)"));

	in = Seated(0, {Member(0, 1, "Me", native::kRttUnknown), Member(1, 1, "Akira", 38)});
	v = room.View(in);
	CHECK(v.phase == NativePhase::InRoom);
	CHECK_EQ(v.code, std::string("7K3M0X1RT9PZ"));
	CHECK_EQ(v.hint, std::string("Now open LIVE Battle > Online Battle > Endless"));
	CHECK_EQ(v.status, std::string("2 of 6 in the room"));
	CHECK_EQ(v.members.size(), size_t{2});
	CHECK(v.members[0].self && v.members[0].host);
	CHECK(v.members[0].ping == PingBand::None);
	CHECK(!v.members[1].self && !v.members[1].host);
	CHECK(v.members[1].ping == PingBand::Good);
	CHECK_EQ(v.members[1].rttMs, 38);
}

// A host whose code service refused or did not answer shares its long ticket, and the room says why under it; the
// sidecar clears the note once the bridge's CODE line comes. A joiner never shows it.
void HostTicketWithoutCode() {
	native::Room room;
	Inputs in;
	CHECK(room.Apply({NativeAction::Kind::Host}, in).kind == Effect::Kind::Host);
	in = Seated(0, {Member(0, 1, "Me", native::kRttUnknown)});
	in.ticket = "2eb323a221ec52e05acb2ad7a1515f157ff0ac2244ddf18d37d78df44b417b67@192.168.0.57:56710";
	in.codeNote = "No room code yet: the code service is busy.";
	ui::NativeRoomView v = room.View(in);
	CHECK_EQ(v.code, in.ticket);
	CHECK_EQ(v.codeNote, in.codeNote);
	in.ticket = "7K3M0X1RT9PZ";
	in.codeNote.clear();
	CHECK(room.View(in).codeNote.empty());

	native::Room guest;
	CHECK(guest.Apply({NativeAction::Kind::Join, "7K3M0X1RT9PZ"}, in).kind == Effect::Kind::Join);
	in = Seated(1, {Member(0, 1, "Host", 20)});
	in.codeNote = "stale";
	CHECK(guest.View(in).codeNote.empty());
}

void JoinByCode() {
	native::Room room;
	Inputs in;
	in.netStatus = "joining the room";
	// The clipboard's words, trimmed; an empty one or an IPv4 address (the legacy direct room) joins nothing.
	CHECK(room.Apply({NativeAction::Kind::Join, "  \r\n"}, in).kind == Effect::Kind::None);
	CHECK_EQ(room.View(in).status, std::string("Copy a room code first: Join pastes it."));
	CHECK(room.Apply({NativeAction::Kind::Join, "192.168.0.189"}, in).kind == Effect::Kind::None);
	CHECK_EQ(room.View(in).status, std::string("That is not a room code."));
	CHECK(room.Apply({NativeAction::Kind::Join, std::string(600, 'A')}, in).kind == Effect::Kind::None);
	const Effect join = room.Apply({NativeAction::Kind::Join, " 7K3M0X1RT9PZ\n"}, in);
	CHECK(join.kind == Effect::Kind::Join);
	CHECK_EQ(join.text, std::string("7K3M0X1RT9PZ"));
	ui::NativeRoomView v = room.View(in);
	CHECK(v.phase == NativePhase::Joining);
	CHECK(!v.isHost);
	CHECK_EQ(v.status, std::string("Joining 7K3M0X1RT9PZ (joining the room)"));
	// The joiner shows the code it joined with, and seat 0 (its host's bridge seats its own xlive first) as the host.
	in = Seated(2, {Member(0, 1, "Akira", 38), Member(1, 1, "Ken", 112)});
	in.ticket.clear();
	v = room.View(in);
	CHECK(v.phase == NativePhase::InRoom);
	CHECK_EQ(v.code, std::string("7K3M-0X1R-T9PZ")); // dashed, as the host's board shows it (a public pick has none)
	CHECK(v.members[0].host);
	CHECK_EQ(native::ShownCode("b3qym2eqrwsv"), std::string("B3QY-M2EQ-RWSV"));
	CHECK_EQ(native::ShownCode("B3QY-M2EQ-RWSV"), std::string("B3QY-M2EQ-RWSV"));
	CHECK_EQ(native::ShownCode("endpointabc123ticket"), std::string("endpointabc123ticket")); // a ticket as it is
	CHECK(!v.members[2].host);
	// A joiner cannot list the room.
	CHECK(room.Apply({NativeAction::Kind::SetPublic, {}, true}, in).kind == Effect::Kind::None);
	CHECK(!room.View(in).isPublic);
}

void MemberRows() {
	native::Room room(Origin::Host);
	// Out of seat order, self missing from the list (a frame's race), a duplicate seat, a seat past the six, and a
	// member that left.
	Inputs in = Seated(1, {Member(4, 2, "Far", 210), Member(0, 1, "Akira", 79), Member(2, 1, "Ken", 80),
	                       Member(2, 1, "Ken again", 5), Member(3, 1, "", native::kRttUnknown), Member(5, 1, "Gone", 12, false),
	                       Member(6, 1, "Seventh", 10)});
	const ui::NativeRoomView v = room.View(in);
	CHECK_EQ(v.members.size(), size_t{6});
	for (size_t i = 0; i < v.members.size(); ++i) CHECK_EQ(v.members[i].seat, static_cast<int>(i));
	CHECK(v.members[1].self && v.members[1].host);
	CHECK_EQ(v.members[1].name, std::string("Me"));
	CHECK(v.members[0].ping == PingBand::Good);
	CHECK(v.members[2].ping == PingBand::Fair);
	CHECK_EQ(v.members[2].name, std::string("Ken"));
	CHECK(v.members[3].ping == PingBand::Measuring);
	CHECK_EQ(v.members[3].rttMs, -1);
	CHECK_EQ(v.members[3].name, std::string("Player"));
	CHECK(v.members[4].ping == PingBand::Poor);
	CHECK(!v.members[5].up);
	CHECK(v.members[5].ping == PingBand::None);
	CHECK_EQ(v.status, std::string("5 of 6 in the room"));
	// The bands' limits are Ember's: under 80, under 150, above.
	CHECK(native::PingOf(Member(1, 1, "", 149), false) == PingBand::Fair);
	CHECK(native::PingOf(Member(1, 1, "", 150), false) == PingBand::Poor);
	CHECK(native::PingOf(Member(1, 1, "", 0), false) == PingBand::Good);
	CHECK(native::PingOf(Member(1, 1, "", 10), true) == PingBand::None);
}

void PublicAndLeave() {
	native::Room room;
	Inputs in;
	room.Apply({NativeAction::Kind::Host}, in);
	// Not before the room is up.
	CHECK(room.Apply({NativeAction::Kind::SetPublic, {}, true}, in).kind == Effect::Kind::None);
	in = Seated(0, {Member(1, 1, "Akira", 38)});
	Effect e = room.Apply({NativeAction::Kind::SetPublic, {}, true}, in);
	CHECK(e.kind == Effect::Kind::SetPublic);
	CHECK_EQ(e.text, std::string("1-0badf00d Me"));
	CHECK(room.View(in).isPublic);
	// The same flag again sends nothing.
	CHECK(room.Apply({NativeAction::Kind::SetPublic, {}, true}, in).kind == Effect::Kind::None);
	e = room.Apply({NativeAction::Kind::SetPublic, {}, false}, in);
	CHECK(e.kind == Effect::Kind::SetPublic);
	CHECK(e.text.empty());

	CHECK(room.Apply({NativeAction::Kind::Browse}, in).kind == Effect::Kind::List);
	CHECK(room.Apply({NativeAction::Kind::Close}, in).kind == Effect::Kind::Close);
	CHECK(room.Apply({NativeAction::Kind::Leave}, in).kind == Effect::Kind::Leave);
	// xlive still reports the old seat until its link drops: home all the same.
	ui::NativeRoomView v = room.View(in);
	CHECK(v.phase == NativePhase::Home);
	CHECK(!v.isPublic);
	CHECK(v.members.empty());
	CHECK(room.Apply({NativeAction::Kind::Leave}, in).kind == Effect::Kind::None);
	// Hosting again: the new bridge may hand out the same seat and generation, which then is the new room's.
	CHECK(room.Apply({NativeAction::Kind::Host}, in).kind == Effect::Kind::Host);
	CHECK(room.View(in).phase == NativePhase::InRoom);
}

void BootRooms() {
	// SFXT_ROOM=join:<code> at boot shows as this player's join.
	native::Room joined(Origin::Join, "QW3R7Y9P0ZXC");
	Inputs in;
	ui::NativeRoomView v = joined.View(in);
	CHECK(v.phase == NativePhase::Joining);
	CHECK(v.canLeave);
	CHECK_EQ(v.code, std::string("QW3R-7Y9P-0ZXC"));
	// SFXT_ROOM=hub: the hub is external, so no leave, no code, no host mark and no public list toggle.
	native::Room hub(Origin::Hub);
	v = hub.View(in);
	CHECK(v.phase == NativePhase::Joining);
	CHECK(v.hub);
	CHECK(!v.canLeave);
	in = Seated(1, {Member(0, 1, "Akira", 38)});
	v = hub.View(in);
	CHECK(v.phase == NativePhase::InRoom);
	CHECK(v.code.empty());
	CHECK(!v.members[0].host && !v.members[1].host);
	CHECK(hub.Apply({NativeAction::Kind::Leave}, in).kind == Effect::Kind::None);
	CHECK(hub.Apply({NativeAction::Kind::SetPublic, {}, true}, in).kind == Effect::Kind::None);
	// SFXT_ROOM=host's ticket comes from the bridge (NetTicket), not from the boot spec.
	native::Room hosted(Origin::Host, "ignored");
	CHECK_EQ(hosted.View(Seated(0, {})).code, std::string("7K3M0X1RT9PZ"));
}

} // namespace

int main() {
	HomeBeforeAnyRoom();
	HostThenSeated();
	HostTicketWithoutCode();
	JoinByCode();
	MemberRows();
	PublicAndLeave();
	BootRooms();
	std::puts("SfxtNativeRoom: all passed");
	return 0;
}
