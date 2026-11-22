// The room's members as this xlive knows them, and the I1 address rules (BUILD_PLAN §2 I1, frozen).
// The bridge or hub is the addressing authority for IN_ADDRs: Members stores the ones it sends, byte for byte, and
// never invents one. The XNADDR a member publishes is its identity XNADDR (BETA4), from its XUID. The functions that compute the I1
// addresses from (seat, gen, nonce) are here for the fakes and the tests, which check that the authority followed I1.
#pragma once

#include "LinkProtocol.hxx"

#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace xlive {

constexpr int kMaxMembers = 6;      // seats 0..5 (D9); the bridge says FULL to a 7th
constexpr uint8_t kMinGen = 1;      // a generation counts handouts of a seat in this room, 1..255
constexpr uint16_t kXnAddrPortOnline = kPortGame;   // XNADDR.wPortOnline, network order in the struct

struct SeatGen {
	uint8_t seat = 0;
	uint8_t gen = 0;
};

// I1: bytes 00 00 g (s+1) in network order, so never 0 or 255.255.255.255.
IN_ADDR MemberInAddr(uint8_t seat, uint8_t gen);
// The (seat, gen) an I1 address encodes, or nothing for an address that is not a room member's.
std::optional<SeatGen> DecodeMemberInAddr(IN_ADDR ina);
// I1: ina = inaOnline = MemberInAddr, wPortOnline = htons(1000), abEnet = 'E' 'M' 00 00 g s,
// abOnline = roomNonce ‖ s ‖ g ‖ 'S' 'F' 'X' 'T' ‖ 00 x6. Identical on every peer.
XNADDR MemberXnAddr(uint8_t seat, uint8_t gen, const link::RoomNonce& roomNonce);
// BETA4: a machine's one XNADDR for its whole process, the only one xlive publishes (XNetGetTitleXnAddr from boot,
// XNetInAddrToXnAddr, session and search records, member lists): it names the XUID, not a seat, so the record the game
// keeps from boot (C 0x7B92A0) and the host address the room gives later are the same 36 bytes (two would be two peers
// and two TCP connections to one machine). ina = inaOnline = 0.0.255.255 (never I1: I1's last byte is 1..6), abEnet
// 'E' 'I' 00 00 00 00, abOnline = 'S' 'F' 'X' 'I' ‖ the XUID (little endian) ‖ 00 x8. A zero XUID gives the zero XNADDR.
// The seat's IN_ADDR (I1) stays the routing address: XNetXnAddrToInAddr maps identity -> XUID -> member -> IN_ADDR.
XNADDR IdentityXnAddr(uint64_t xuid);
// What Members stores for a member: its identity XNADDR, or the bridge's I1 XNADDR for a member with no XUID (fakes).
XNADDR PublishedXnAddr(uint64_t xuid, const XNADDR& bridgeXnAddr);
// The XUID an identity XNADDR names, or nothing for any other XNADDR.
std::optional<uint64_t> DecodeIdentityXnAddr(const XNADDR& xnaddr);
struct MemberRecord {
	uint8_t seat = 0;
	uint8_t gen = 0;
	bool up = false;
	IN_ADDR ina{};
	XNADDR xnaddr{};
	uint64_t xuid = 0;
	uint16_t rttMs = link::kRttUnknown;
	std::string name;
};

// What XNetGetConnectStatus reports for an address: a member that is up, one that has left (its generation is
// over: a rejoin is a new address), or one this room has not heard of yet.
enum class MemberState : uint8_t {
	Unknown,
	Up,
	Left,
};

// Thread-safe: the transport's events write it, the game's threads read it. Lookups return copies, so a reader
// never holds a record the link is changing.
class Members {
public:
	// SEAT: this xlive's own place in the room. A new seat starts a new room view (the link came back). selfXuid names
	// this machine (its record's XNADDR is IdentityXnAddr(selfXuid)).
	void OnSeat(const link::Seat& seat, uint64_t selfXuid = 0);
	// MEMBER: a member came up, changed (rtt, name) or went down. A member up on a seat with a new generation ends the
	// previous generation's record.
	void OnMember(const link::Member& member);
	// The link is gone: every member, self included, is gone with it.
	void OnLinkDown();

	std::optional<MemberRecord> Self() const;
	link::RoomNonce RoomNonce() const;
	// The current member on a seat (up only).
	std::optional<MemberRecord> BySeat(uint8_t seat) const;
	// Any member this room has had at that address, up or left; self included.
	std::optional<MemberRecord> ByInAddr(IN_ADDR ina) const;
	// The member with this XNADDR: the one up, else the latest that left (a rejoin keeps its XNADDR).
	std::optional<MemberRecord> ByXnAddr(const XNADDR& xnaddr) const;
	MemberState StateOf(IN_ADDR ina) const;
	// The name of the latest member this room view has had with this XUID, up or left (XUserFindUsers).
	std::optional<std::string> NameOf(uint64_t xuid) const;
	// The members that are up, self included, by seat.
	std::vector<MemberRecord> Up() const;

private:
	MemberRecord* Find(IN_ADDR ina);
	const MemberRecord* Find(IN_ADDR ina) const;

	mutable std::mutex lock_;
	std::optional<SeatGen> self_;
	link::RoomNonce roomNonce_{};
	// Every (seat, gen) of this room view, up or left: a left address must keep answering LOST, never PENDING. At most
	// 6 x 255 entries over a room's life; a new SEAT clears it.
	std::vector<MemberRecord> history_;
};

} // namespace xlive
