#pragma once
// The native room's model (BUILD_PLAN UI1): what the Online home and the room screen (ui::RoomScreen::DrawNative) show
// with Ember's xlive.dll loaded, and what the player's actions ask the sidecar to do. Plain data in and out, no
// Windows, network or game: RoomOverlay.cxx feeds it EmberNet's members (I6) and the bridge's status, and carries out
// its Effects with SC1's native spawn (NetHost, NetJoin, NetLeave). The lab and the unit tests run the same code.
#include "EmberNet.h"
#include "ui/RoomScreen.hxx"
#include <string>
#include <string_view>
#include <vector>

namespace sfxt::native {

// D9: the bridge refuses a seventh member (the screen's Members panel counts against the same).
constexpr int kMaxMembers = ui::kMaxMembers;
// EmberNetMember::rttMs while the bridge has no measure (I2 MEMBER rttMs 0xFFFF).
constexpr int kRttUnknown = 0xFFFF;

// How this instance came to its room: it hosted or joined one (its own bridge), or SFXT_ROOM=hub put it in the
// e2e hub, which runs outside the game.
enum class Origin { None, Host, Join, Hub };

// SFXT-SHELL: the failures NetStatus can say, by name, so the screens tell them apart without matching its prose. The
// sidecar says each in NetFaultWords' words (Sidecar.cxx: SpawnBridge, the bridge's reader, CodeErrorText's joiner
// lines), and NetFaultOf reads a status back: a status that starts with a fault's words is that fault.
// HostUnreachable: the guest's bridge dialled the whole window and nobody answered (its `JOIN-ERROR unreachable`, I5).
// BridgeStopped: a guest's bridge ended before it reached the room without saying why (a guest prints LINK only once
// it reached the host, so that is not an old bridge; a host's silent end before LINK is OldBridge).
// BridgeStopped stays last: NativeRoom.cxx kAllFaults lists every fault and checks its size against it.
enum class NetFault {
	None, NoBridge, OldBridge, BridgePortBusy, UnknownCode, NotACode, CodeBusy, CodeUnreachable, HostUnreachable, BridgeStopped
};
constexpr const char* NetFaultWords(NetFault fault) {
	switch (fault) {
	case NetFault::None: break;
	case NetFault::NoBridge: return "bridge.exe not found";
	case NetFault::OldBridge: return "bridge too old for the native room";
	case NetFault::BridgePortBusy: return "the netplay bridge could not take its port (something else is using it); try again";
	case NetFault::UnknownCode: return "no room with that code";
	case NetFault::NotACode: return "that is not a room code";
	case NetFault::CodeBusy: return "the room code service is busy, try again in a minute";
	case NetFault::CodeUnreachable: return "the room code service cannot be reached";
	case NetFault::HostUnreachable: return "the room is closed or its host went offline: ask for a fresh code";
	case NetFault::BridgeStopped: return "the netplay bridge stopped before it reached the room";
	}
	return "";
}
NetFault NetFaultOf(std::string_view status);

// What the sidecar knows this frame.
struct Inputs {
	bool seated = false;              // EmberNet_Self
	EmberNetMember self{};
	std::vector<EmberNetMember> members; // EmberNet_Members, self included
	std::string ticket;               // NetTicket: the host's room code once stored, else its ticket
	std::string codeNote;             // NetCodeNote: why a host's ticket is not a code yet, "" otherwise
	std::string netStatus;            // NetStatus
	NetFault netFault = NetFault::None; // NetFaultOf(netStatus)
	std::string blocked;              // why rooms may not be made or joined now (expiry, no save, DataBlock), "" when they may
	std::string warning;              // our server no longer serves this build (it still tries)
	std::vector<ui::ListedRoom> rooms; // the public list (ListedRoomsNow)
	bool listing = false;
	std::string version;
	std::string dataTarget;           // the game data every player needs (RoomDataTarget: "Complete PC Fix v1.2")
	std::string dataUpdate;           // RoomDataUpdate: "This game is Complete PC Fix v1.1: update it to v1.2", or ""
};

// What to do when this game's data differs from a room's (B169: the same Ember, other data): the local cause when it is
// known (`update`), else what every player needs (`target`, "" without a manifest). The peers compare only the room
// version (a hash of the fingerprint), so the text names every part of it, the guest characters (`;guests=`) included.
inline std::string DataAdvice(const std::string& target, const std::string& update) {
	if (!update.empty()) return update;
	return "Different game data or Ember settings (game version, files, voice language or guest characters): everyone needs " +
	       (target.empty() ? std::string("the same game data") : target) + " and the same Ember";
}

// Why this game may not make or join rooms because of its data (an outdated release, `update` from RoomDataUpdate: the
// owner's rule, Beta 14, "v1.1 must not play online"), or "" when it may. Local only: nothing on the wire changes, and a
// manifest that did not load gives an empty `update`, so rooms stay open then (EMBER_PATCH.md "Outdated releases").
inline std::string DataBlock(const std::string& update) {
	return update.empty() ? std::string() : update + ". Online rooms are closed to it until then; it still plays offline.";
}

// What an action asks of the sidecar.
struct Effect {
	enum class Kind { None, Host, Join, Leave, List, SetPublic, Close };
	Kind kind = Kind::None;
	// Join: the code or ticket. SetPublic: the bridge's `!public` words ("<version> <name>"), empty to unlist.
	std::string text;
};

// Ember's bands (LatencyMark.hxx: under 80 ms, under 150 ms, above); none for yourself or a member gone.
ui::PingBand PingOf(const EmberNetMember& member, bool self);
// A code as two spellings of it compare: its letters (upper case) and digits only, so "5vep-mzt8-hfvw" (typed) and
// "5VEPMZT85HFVW" (the public list's) are one code.
std::string CodeKey(std::string_view code);
// A short code as the board shows it: XXXX-XXXX-XXXX from any spelling of it (the public list's has no dashes); any
// other text (a ticket) as it is.
std::string ShownCode(std::string_view code);
// What Join says, once, for a code this PC hosted (B165: players joined their own closed room and waited 50 s).
constexpr const char* kOwnRoomNotice =
	"That is the code of a room this PC hosted, closed now: ask the host for theirs. Join again to try it anyway.";

class Room {
public:
	// `boot` and `bootCode` are SFXT_ROOM's (instance::BootRoom): a room opened at boot shows as this player's.
	explicit Room(Origin boot = Origin::None, std::string bootCode = {});
	ui::NativeRoomView View(const Inputs& in) const;
	Effect Apply(const ui::NativeAction& action, const Inputs& in);
	bool Hosting() const { return origin_ == Origin::Host; }

	// B165: the rooms this PC hosted lately, newest last, one per hosting session (kHostedKept at most; saved with the
	// settings): the session's ticket, replaced by its short code when that comes (a room that never gets one keeps the
	// ticket). A Join of one is refused once with kOwnRoomNotice; the next Join of the same code goes ahead.
	// NoteHosted: true when the list changed.
	static constexpr std::size_t kHostedKept = 4;
	bool NoteHosted(const std::string& code);
	const std::vector<std::string>& Hosted() const { return hosted_; }
	void SetHosted(std::vector<std::string> codes);

private:
	bool Seated(const Inputs& in) const;

	Origin origin_;
	std::string code_; // Join: what the player joined with
	bool public_ = false;
	// Said once in the status, until the next action: why the last one did nothing.
	std::string notice_;
	// The seat xlive held when the player left: its link drops a moment after the bridge stops, and until then
	// EmberNet may still report it.
	int leftSeat_ = -1, leftGen_ = -1;
	std::vector<std::string> hosted_;
	bool sessionNoted_ = false; // hosted_.back() is this hosting session's slot (Apply(Host) opens a new one)
	std::string warned_; // the CodeKey kOwnRoomNotice was said for, until another Join
};

} // namespace sfxt::native
