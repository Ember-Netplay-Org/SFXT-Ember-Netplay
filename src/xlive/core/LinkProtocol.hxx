// The local link between Ember's xlive.dll and its bridge or the hub (BUILD_PLAN §2 I2, version 1, frozen).
// TCP frames are [u32 LE n][u8 type][n-1 bytes body], n <= 65536; integers LE, IN_ADDR 4 raw bytes, XNADDR 36 raw
// bytes, strings u8 length + UTF-8. Datagrams go over UDP as [u8 kind][u8 seat][u16 LE srcPort][u16 LE dstPort]
// [payload]. The Rust bridge has its own codec of the same spec; tests/data/link-golden.json holds the bytes both
// must produce.
#pragma once

#include "XliveTypes.hxx"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <variant>
#include <vector>

namespace xlive::link {

constexpr uint16_t kVersion = 1;
constexpr size_t kMaxFrame = 65536;          // n: the type byte and the body
constexpr size_t kFrameHeader = 4;           // the u32 n
constexpr size_t kMaxTcpChunk = 16 * 1024;   // TCP_DATA bytes per frame
constexpr size_t kMaxString = 255;           // a u8 length
constexpr size_t kDatagramHeader = 6;
constexpr uint8_t kAnySeat = 0xFF;           // HELLO.requestedSeat: whichever is free
constexpr uint8_t kAllOthers = 0xFF;         // LINE and datagram destination: every other member
constexpr uint16_t kRttUnknown = 0xFFFF;
// Connection ids: xlive allocates its own (TCP_OPEN) with the high bit clear, the bridge its own (TCP_INCOMING) with it
// set, so the two never collide on one link.
constexpr uint32_t kBridgeConnBit = 0x80000000u;

using RoomNonce = std::array<uint8_t, 8>;

enum class Direction : uint8_t {
	ToBridge,   // x→b: written by xlive
	ToXlive,    // b→x: written by the bridge or the hub
};

enum class FrameType : uint8_t {
	Hello = 0x01,
	Seat = 0x02,
	Member = 0x03,
	Deny = 0x04,
	TcpOpen = 0x10,
	TcpIncoming = 0x11,
	TcpAccepted = 0x12,
	TcpRefused = 0x13,
	TcpData = 0x14,
	TcpFin = 0x15,
	TcpReset = 0x16,
	SessionPut = 0x20,
	Session = 0x21,
	SessionDel = 0x22,
	Line = 0x30,
	Bye = 0x3F,
};

enum class DenyReason : uint8_t {
	Full = 1,
	DuplicateXuid = 2,
	Version = 3,
};

struct Hello {
	uint16_t version = kVersion;
	uint32_t pid = 0;
	uint8_t requestedSeat = kAnySeat;   // honoured by the hub only
	uint16_t portBase = 0;              // B (I4): the hub binds this member's GGPO ports from it
	uint64_t xuid = 0;
	std::string name;
};

struct Seat {
	uint8_t seat = 0;
	uint8_t gen = 0;
	IN_ADDR ina{};
	XNADDR xnaddr{};
	RoomNonce roomNonce{};
};

// Sent for every member on SEAT, on every change, and when rtt moves by 2 ms or more (at most once a second each).
struct Member {
	uint8_t seat = 0;
	uint8_t gen = 0;
	bool up = false;
	IN_ADDR ina{};
	XNADDR xnaddr{};
	uint64_t xuid = 0;
	uint16_t rttMs = kRttUnknown;
	std::string name;
};

struct Deny {
	DenyReason reason = DenyReason::Full;   // the bridge closes the link after it
};

struct TcpOpen {
	uint32_t conn = 0;   // xlive-allocated (high bit clear)
	uint16_t srcPort = 0;
	uint8_t dstSeat = 0;
	uint16_t dstPort = 0;
};

struct TcpIncoming {
	uint32_t conn = 0;   // bridge-allocated (high bit set)
	uint8_t srcSeat = 0;
	uint8_t srcGen = 0;
	uint16_t srcPort = 0;
	uint16_t dstPort = 0;
};

// TCP_ACCEPTED, TCP_REFUSED, TCP_FIN and TCP_RESET: the same body, a connection id. Accepted/refused answer an OPEN
// (b→x) or an INCOMING (x→b).
enum class TcpSignal : uint8_t {
	Accepted = static_cast<uint8_t>(FrameType::TcpAccepted),
	Refused = static_cast<uint8_t>(FrameType::TcpRefused),
	Fin = static_cast<uint8_t>(FrameType::TcpFin),
	Reset = static_cast<uint8_t>(FrameType::TcpReset),
};

struct TcpControl {
	TcpSignal signal = TcpSignal::Accepted;
	uint32_t conn = 0;
};

struct TcpData {
	uint32_t conn = 0;
	std::vector<uint8_t> bytes;   // at most kMaxTcpChunk
};

struct SessionContext {
	uint32_t id = 0;
	uint32_t value = 0;
};

// The XUSER_DATA value of one property, in LE: int32, int64, double, float, FILETIME, a UTF-16LE string with its NUL,
// or binary. The type byte says which.
struct SessionProperty {
	uint32_t id = 0;
	uint8_t type = XUSER_DATA_TYPE_INT32;
	std::vector<uint8_t> value;
};

// A host's advertised session, as the bridge stores it per (seat, xnkid) and hands it to every member.
struct SessionRecord {
	XNKID xnkid{};
	XNKEY xnkey{};
	uint32_t flags = 0;
	uint32_t maxPublic = 0;
	uint32_t maxPrivate = 0;
	uint32_t filledPublic = 0;
	uint32_t filledPrivate = 0;
	uint32_t startCount = 0;
	bool qosEnabled = false;
	std::vector<uint8_t> qos;                    // the host's XNetQosListen SET_DATA blob
	std::vector<SessionContext> contexts;
	std::vector<SessionProperty> properties;
};

struct SessionPut {
	SessionRecord record;
};

struct Session {
	uint8_t hostSeat = 0;
	SessionRecord record;
};

// x→b carries the xnkid only (the sender is the host); b→x names the host seat too. Also sent b→x when the host
// member goes down.
struct SessionDel {
	uint8_t hostSeat = 0;   // b→x only
	XNKID xnkid{};
};

// x→b: seat = destination (kAllOthers = every other member); b→x: seat = the sender.
struct Line {
	uint8_t seat = kAllOthers;
	std::string text;
};

struct Bye {};

using Frame = std::variant<Hello, Seat, Member, Deny, TcpOpen, TcpIncoming, TcpControl, TcpData, SessionPut, Session,
	SessionDel, Line, Bye>;

FrameType TypeOf(const Frame& frame);
// Which way a frame may travel: ToBridge, ToXlive, or both.
bool Allowed(FrameType type, Direction direction);

// Appends the whole frame (with its length prefix) to out. False, with out unchanged, when the frame cannot be sent that
// way or does not fit the format (a string over 255 B, a TCP chunk over 16 KiB, a list over 65535, a frame over n max).
bool Encode(const Frame& frame, Direction direction, std::vector<uint8_t>& out);

enum class DecodeStatus : uint8_t {
	Ok,          // one frame decoded; consumed says how many bytes it took
	NeedMore,    // the bytes end inside a frame: read more and call again with all of them
	Oversized,   // n is 0 or above kMaxFrame: the stream is unusable, close the link
	Malformed,   // an unknown type, one not sent this way, or a body of the wrong length: close the link
};

// Decodes the first frame of a stream that arrives in the given direction.
DecodeStatus Decode(const uint8_t* data, size_t size, Direction direction, Frame& out, size_t& consumed);

enum class DatagramKind : uint8_t {
	Register = 0,   // empty, every second after SEAT until the bridge echoes one back
	Vdp = 1,
	Udp = 2,
};

// Going out, seat = destination (kAllOthers = every other member); coming in, the source. The payload passes byte for
// byte (the VDP game-data length is the game's own).
struct Datagram {
	DatagramKind kind = DatagramKind::Vdp;
	uint8_t seat = 0;
	uint16_t srcPort = 0;
	uint16_t dstPort = 0;
	std::vector<uint8_t> payload;
};

void EncodeDatagram(const Datagram& datagram, std::vector<uint8_t>& out);
// False for a datagram shorter than its header or of an unknown kind.
bool DecodeDatagram(const uint8_t* data, size_t size, Datagram& out);

} // namespace xlive::link
