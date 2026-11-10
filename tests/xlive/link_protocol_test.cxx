// The I2 link codec (BUILD_PLAN §2 I2): every frame round-trips in each direction it may travel, a truncated or
// oversized frame fails cleanly, and the bytes match tests/data/link-golden.json, which the Rust bridge checks its own
// codec against. After a deliberate protocol change (a plan update first), rewrite the golden file with
//   SfxtLinkProtocolTest --write-golden <path to tests/data/link-golden.json>
#include "LinkProtocol.hxx"
#include "test_support.hxx"

#include <nlohmann/json.hpp>

#include <cstring>
#include <fstream>
#include <string>
#include <vector>

using namespace xlive;
using namespace xlive::link;

namespace {

struct Sample {
	const char* name;
	Direction direction;
	Frame frame;
	bool fixedSize;   // every body byte is a field: one byte short must fail (not so for a trailing bytes field)
};

XNADDR SampleXnAddr(uint8_t seat, uint8_t gen) {
	XNADDR x{};
	x.ina.S_un.S_un_b = {0, 0, gen, static_cast<uint8_t>(seat + 1)};
	x.inaOnline = x.ina;
	x.wPortOnline = htons(1000);
	for (int i = 0; i < 6; ++i) x.abEnet[i] = static_cast<BYTE>(0xE0 + i);
	for (int i = 0; i < 20; ++i) x.abOnline[i] = static_cast<BYTE>(0xA0 + i);
	return x;
}

SessionRecord SampleRecord() {
	SessionRecord r;
	for (int i = 0; i < 8; ++i) r.xnkid.ab[i] = static_cast<BYTE>(i == 0 ? 0x85 : i);
	for (int i = 0; i < 16; ++i) r.xnkey.ab[i] = static_cast<BYTE>(0x40 + i);
	r.flags = kSessionHost | kSessionUsesPresence | kSessionUsesStats | kSessionUsesMatchmaking | kSessionUsesPeerNetwork;
	r.maxPublic = 5;
	r.maxPrivate = 1;
	r.filledPublic = 2;
	r.filledPrivate = 1;
	r.startCount = 6;
	r.qosEnabled = true;
	r.qos = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};   // the game's 12-byte SET_DATA blob
	r.contexts = {{kContextGameType, 1}, {kContextGameMode, 3}, {2, 7}};
	SessionProperty version{kPropertyVersion, XUSER_DATA_TYPE_INT32, {0xF1, 0x6A, 0x77, 0x1A}};   // 444020209
	SessionProperty puid{kPropertyGamerPuid, XUSER_DATA_TYPE_INT64, {0x21, 0x43, 0x65, 0x87, 0, 0, 0x09, 0}};
	SessionProperty host{kPropertyGamerHostname, XUSER_DATA_TYPE_UNICODE, {'K', 0, 'a', 0, 't', 0, 0, 0}};
	r.properties = {version, puid, host};
	return r;
}

std::vector<Sample> Samples() {
	Hello hello;
	hello.pid = 0x1234;
	hello.requestedSeat = 2;
	hello.portBase = 17100;
	hello.xuid = 0x0009E2E000000001ull;
	hello.name = "Player1";

	Seat seat;
	seat.seat = 1;
	seat.gen = 3;
	seat.ina = SampleXnAddr(1, 3).ina;
	seat.xnaddr = SampleXnAddr(1, 3);
	seat.roomNonce = {1, 2, 3, 4, 5, 6, 7, 8};

	Member member;
	member.seat = 2;
	member.gen = 1;
	member.up = true;
	member.ina = SampleXnAddr(2, 1).ina;
	member.xnaddr = SampleXnAddr(2, 1);
	member.xuid = 0x0009000012345678ull;
	member.rttMs = 42;
	member.name = "sokiee";
	Member down = member;
	down.up = false;
	down.rttMs = kRttUnknown;

	std::vector<uint8_t> bytes(300);
	for (size_t i = 0; i < bytes.size(); ++i) bytes[i] = static_cast<uint8_t>(i * 7);
	XNKID xnkid = SampleRecord().xnkid;

	return {
		{"hello", Direction::ToBridge, hello, true},
		{"seat", Direction::ToXlive, seat, true},
		{"member_up", Direction::ToXlive, member, true},
		{"member_down", Direction::ToXlive, down, true},
		{"deny_full", Direction::ToXlive, Deny{DenyReason::Full}, true},
		{"deny_duplicate_xuid", Direction::ToXlive, Deny{DenyReason::DuplicateXuid}, true},
		{"deny_version", Direction::ToXlive, Deny{DenyReason::Version}, true},
		{"tcp_open", Direction::ToBridge, TcpOpen{7, 49152, 3, 1000}, true},
		{"tcp_incoming", Direction::ToXlive, TcpIncoming{kBridgeConnBit | 5, 2, 1, 54851, 1000}, true},
		{"tcp_accepted_to_xlive", Direction::ToXlive, TcpControl{TcpSignal::Accepted, 7}, true},
		{"tcp_accepted_to_bridge", Direction::ToBridge, TcpControl{TcpSignal::Accepted, kBridgeConnBit | 5}, true},
		{"tcp_refused_to_xlive", Direction::ToXlive, TcpControl{TcpSignal::Refused, 8}, true},
		{"tcp_refused_to_bridge", Direction::ToBridge, TcpControl{TcpSignal::Refused, kBridgeConnBit | 6}, true},
		{"tcp_data_to_bridge", Direction::ToBridge, TcpData{7, bytes}, false},
		{"tcp_data_to_xlive", Direction::ToXlive, TcpData{kBridgeConnBit | 5, {0x19, 0x01, 0x00}}, false},
		{"tcp_fin_to_bridge", Direction::ToBridge, TcpControl{TcpSignal::Fin, 7}, true},
		{"tcp_fin_to_xlive", Direction::ToXlive, TcpControl{TcpSignal::Fin, kBridgeConnBit | 5}, true},
		{"tcp_reset_to_bridge", Direction::ToBridge, TcpControl{TcpSignal::Reset, 7}, true},
		{"tcp_reset_to_xlive", Direction::ToXlive, TcpControl{TcpSignal::Reset, 9}, true},
		{"session_put", Direction::ToBridge, SessionPut{SampleRecord()}, true},
		{"session_put_empty", Direction::ToBridge, SessionPut{SessionRecord{}}, true},
		{"session", Direction::ToXlive, Session{0, SampleRecord()}, true},
		{"session_del_to_bridge", Direction::ToBridge, SessionDel{0, xnkid}, true},
		{"session_del_to_xlive", Direction::ToXlive, SessionDel{4, xnkid}, true},
		{"line_to_bridge_all", Direction::ToBridge, Line{kAllOthers, "bslots 1 3"}, false},
		{"line_to_bridge_one", Direction::ToBridge, Line{2, "sum 0.1 600 deadbeef"}, false},
		{"line_to_xlive", Direction::ToXlive, Line{1, "bend 1"}, false},
		{"line_empty", Direction::ToXlive, Line{3, ""}, false},
		{"bye", Direction::ToBridge, Bye{}, true},
	};
}

struct DatagramSample {
	const char* name;
	Datagram datagram;
};

std::vector<DatagramSample> DatagramSamples() {
	return {
		{"register", {DatagramKind::Register, 0, 0, 0, {}}},
		{"vdp_to_seat", {DatagramKind::Vdp, 2, 1000, 1000, {0x0E, 0x00, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14}}},
		{"vdp_ping", {DatagramKind::Vdp, 1, 1002, 1002, {0x04, 0x00, 0x00, 0x00, 0x01, 0x01}}},
		{"udp_broadcast", {DatagramKind::Udp, kAllOthers, 1001, 1001, {0xAA, 0xBB}}},
	};
}

std::string Hex(const std::vector<uint8_t>& bytes) {
	static const char* digits = "0123456789abcdef";
	std::string s;
	for (uint8_t b : bytes) {
		s += digits[b >> 4];
		s += digits[b & 15];
	}
	return s;
}

std::vector<uint8_t> Encoded(const Frame& frame, Direction direction) {
	std::vector<uint8_t> out;
	CHECK(Encode(frame, direction, out));
	return out;
}

const char* DirectionName(Direction d) { return d == Direction::ToBridge ? "to_bridge" : "to_xlive"; }

nlohmann::json Golden() {
	nlohmann::json frames = nlohmann::json::array();
	for (const Sample& s : Samples()) {
		char type[8];
		std::snprintf(type, sizeof type, "0x%02x", static_cast<unsigned>(TypeOf(s.frame)));
		frames.push_back({{"name", s.name}, {"direction", DirectionName(s.direction)}, {"type", type},
			{"hex", Hex(Encoded(s.frame, s.direction))}});
	}
	nlohmann::json datagrams = nlohmann::json::array();
	for (const DatagramSample& s : DatagramSamples()) {
		std::vector<uint8_t> out;
		EncodeDatagram(s.datagram, out);
		datagrams.push_back({{"name", s.name}, {"hex", Hex(out)}});
	}
	return {{"spec", "BUILD_PLAN.md I2, link protocol version 1"}, {"version", kVersion}, {"frames", frames},
		{"datagrams", datagrams}};
}

// Every frame decodes to what was encoded, in the direction it was encoded for: decode then encode gives the same
// bytes, and every field is in the bytes.
void RoundTrips() {
	for (const Sample& s : Samples()) {
		std::vector<uint8_t> bytes = Encoded(s.frame, s.direction);
		CHECK(Allowed(TypeOf(s.frame), s.direction));
		Frame back;
		size_t used = 0;
		CHECK_EQ(Decode(bytes.data(), bytes.size(), s.direction, back, used), DecodeStatus::Ok);
		CHECK_EQ(used, bytes.size());
		CHECK_EQ(back.index(), s.frame.index());
		CHECK(Encoded(back, s.direction) == bytes);
	}
	// A few fields by name, so a codec that drops one in both directions still fails.
	std::vector<uint8_t> bytes = Encoded(Samples()[0].frame, Direction::ToBridge);
	Frame back;
	size_t used = 0;
	CHECK_EQ(Decode(bytes.data(), bytes.size(), Direction::ToBridge, back, used), DecodeStatus::Ok);
	const Hello& hello = std::get<Hello>(back);
	CHECK_EQ(hello.version, kVersion);
	CHECK_EQ(hello.pid, 0x1234u);
	CHECK_EQ(hello.requestedSeat, 2);
	CHECK_EQ(hello.portBase, 17100);
	CHECK_EQ(hello.xuid, 0x0009E2E000000001ull);
	CHECK_EQ(hello.name, std::string("Player1"));

	SessionRecord record = SampleRecord();
	bytes = Encoded(Session{3, record}, Direction::ToXlive);
	CHECK_EQ(Decode(bytes.data(), bytes.size(), Direction::ToXlive, back, used), DecodeStatus::Ok);
	const Session& session = std::get<Session>(back);
	CHECK_EQ(session.hostSeat, 3);
	CHECK(session.record.xnkid == record.xnkid);
	CHECK_EQ(session.record.startCount, 6u);
	CHECK(session.record.qosEnabled);
	CHECK(session.record.qos == record.qos);
	CHECK_EQ(session.record.contexts.size(), 3u);
	CHECK_EQ(session.record.contexts[1].id, kContextGameMode);
	CHECK_EQ(session.record.contexts[1].value, 3u);
	CHECK_EQ(session.record.properties.size(), 3u);
	CHECK_EQ(session.record.properties[2].id, kPropertyGamerHostname);
	CHECK_EQ(session.record.properties[2].type, XUSER_DATA_TYPE_UNICODE);
	CHECK(session.record.properties[2].value == record.properties[2].value);

	// SESSION_DEL is the one frame whose body depends on the direction: only b→x names the host.
	XNKID xnkid = record.xnkid;
	CHECK_EQ(Encoded(SessionDel{4, xnkid}, Direction::ToBridge).size(), 4u + 1 + 8);
	CHECK_EQ(Encoded(SessionDel{4, xnkid}, Direction::ToXlive).size(), 4u + 1 + 1 + 8);
}

// The layout by hand, for one frame of each shape: the golden file must not merely agree with itself.
void BytesByHand() {
	Hello hello;
	hello.pid = 0x01020304;
	hello.requestedSeat = kAnySeat;
	hello.portBase = 17000;   // 0x4268
	hello.xuid = 0x0009000000000005ull;
	hello.name = "ab";
	const std::vector<uint8_t> helloBytes = {
		0x15, 0x00, 0x00, 0x00,   // n = 1 + 2 + 4 + 1 + 2 + 8 + 1 + 2
		0x01,                     // HELLO
		0x01, 0x00,               // version 1
		0x04, 0x03, 0x02, 0x01,   // pid
		0xFF,                     // any seat
		0x68, 0x42,               // port base
		0x05, 0x00, 0x00, 0x00, 0x00, 0x00, 0x09, 0x00,   // xuid
		0x02, 'a', 'b',           // name
	};
	CHECK(Encoded(hello, Direction::ToBridge) == helloBytes);

	const std::vector<uint8_t> openBytes = {0x0A, 0, 0, 0, 0x10, 0x07, 0, 0, 0, 0x00, 0xC0, 0x03, 0xE8, 0x03};
	CHECK(Encoded(TcpOpen{7, 49152, 3, 1000}, Direction::ToBridge) == openBytes);

	const std::vector<uint8_t> lineBytes = {0x05, 0, 0, 0, 0x30, 0x02, 'h', 'e', 'y'};
	CHECK(Encoded(Line{2, "hey"}, Direction::ToXlive) == lineBytes);

	std::vector<uint8_t> datagram;
	EncodeDatagram({DatagramKind::Vdp, 2, 1000, 1002, {0xAB}}, datagram);
	const std::vector<uint8_t> datagramBytes = {0x01, 0x02, 0xE8, 0x03, 0xEA, 0x03, 0xAB};
	CHECK(datagram == datagramBytes);
}

void TruncatedFails() {
	for (const Sample& s : Samples()) {
		std::vector<uint8_t> bytes = Encoded(s.frame, s.direction);
		Frame out;
		size_t used = 99;
		// Any prefix is an unfinished frame: wait for more, take nothing.
		for (size_t n = 0; n < bytes.size(); ++n) {
			CHECK_EQ(Decode(bytes.data(), n, s.direction, out, used), DecodeStatus::NeedMore);
			CHECK_EQ(used, 0u);
		}
		// A length that ends the body early: the fields no longer fit.
		if (s.fixedSize && bytes.size() > kFrameHeader + 1) {
			std::vector<uint8_t> shortBody(bytes.begin(), bytes.end() - 1);
			// n - 1 through its low byte; skipped for an n whose low byte would borrow.
			shortBody[0] = static_cast<uint8_t>(shortBody[0] - 1);
			if (shortBody[0] != 0xFF) {
				CHECK_EQ(Decode(shortBody.data(), shortBody.size(), s.direction, out, used), DecodeStatus::Malformed);
			}
			// And a body with a byte too many.
			std::vector<uint8_t> longBody = bytes;
			longBody.push_back(0);
			longBody[0] = static_cast<uint8_t>(longBody[0] + 1);
			if (longBody[0] != 0) {
				CHECK_EQ(Decode(longBody.data(), longBody.size(), s.direction, out, used), DecodeStatus::Malformed);
			}
		}
	}
	// A count that promises more contexts than the body holds.
	std::vector<uint8_t> put = Encoded(SessionPut{SampleRecord()}, Direction::ToBridge);
	std::vector<uint8_t> lying = Encoded(SessionPut{SessionRecord{}}, Direction::ToBridge);
	// Empty record: ... u16 qosLen(0) u16 nCtx(0) u16 nProp(0); point nCtx at 0xFFFF.
	lying[lying.size() - 4] = 0xFF;
	lying[lying.size() - 3] = 0xFF;
	Frame out;
	size_t used = 0;
	CHECK_EQ(Decode(lying.data(), lying.size(), Direction::ToBridge, out, used), DecodeStatus::Malformed);
	CHECK_EQ(Decode(put.data(), put.size(), Direction::ToBridge, out, used), DecodeStatus::Ok);
}

void OversizedFails() {
	Frame out;
	size_t used = 0;
	const uint8_t zero[] = {0, 0, 0, 0, 0x3F};
	CHECK_EQ(Decode(zero, sizeof zero, Direction::ToBridge, out, used), DecodeStatus::Oversized);
	const uint8_t huge[] = {0x01, 0x00, 0x01, 0x00, 0x14};   // n = 65537
	CHECK_EQ(Decode(huge, sizeof huge, Direction::ToBridge, out, used), DecodeStatus::Oversized);
	const uint8_t wild[] = {0xFF, 0xFF, 0xFF, 0xFF};
	CHECK_EQ(Decode(wild, sizeof wild, Direction::ToXlive, out, used), DecodeStatus::Oversized);

	// What the format cannot carry is refused at the sender, leaving its buffer as it was.
	std::vector<uint8_t> buffer = {0xAA};
	CHECK(!Encode(TcpData{1, std::vector<uint8_t>(kMaxTcpChunk + 1)}, Direction::ToBridge, buffer));
	CHECK(Encode(TcpData{1, std::vector<uint8_t>(kMaxTcpChunk)}, Direction::ToBridge, buffer));
	buffer.assign(1, 0xAA);
	Hello longName;
	longName.name.assign(kMaxString + 1, 'x');
	CHECK(!Encode(longName, Direction::ToBridge, buffer));
	CHECK(!Encode(Line{1, std::string(kMaxFrame, 'x')}, Direction::ToBridge, buffer));
	CHECK(Encode(Line{1, std::string(kMaxFrame - 2, 'x')}, Direction::ToBridge, buffer));   // n = 65536 exactly
	buffer.assign(1, 0xAA);
	SessionRecord bigQos;
	bigQos.qos.resize(0x10000);
	CHECK(!Encode(SessionPut{bigQos}, Direction::ToBridge, buffer));
	CHECK(buffer == std::vector<uint8_t>{0xAA});
}

void WrongWayFails() {
	Frame out;
	size_t used = 0;
	std::vector<uint8_t> buffer;
	// Each one-way frame is refused the other way, both when encoding and decoding.
	for (const Sample& s : Samples()) {
		FrameType type = TypeOf(s.frame);
		Direction other = s.direction == Direction::ToBridge ? Direction::ToXlive : Direction::ToBridge;
		if (Allowed(type, other)) continue;
		CHECK(!Encode(s.frame, other, buffer));
		std::vector<uint8_t> bytes = Encoded(s.frame, s.direction);
		CHECK_EQ(Decode(bytes.data(), bytes.size(), other, out, used), DecodeStatus::Malformed);
	}
	CHECK(buffer.empty());
	const uint8_t unknown[] = {0x01, 0, 0, 0, 0x05};
	CHECK_EQ(Decode(unknown, sizeof unknown, Direction::ToXlive, out, used), DecodeStatus::Malformed);
	// MEMBER's up byte is 1 or 0; DENY's reason one of three.
	Member member;
	std::vector<uint8_t> bytes = Encoded(member, Direction::ToXlive);
	bytes[kFrameHeader + 3] = 2;
	CHECK_EQ(Decode(bytes.data(), bytes.size(), Direction::ToXlive, out, used), DecodeStatus::Malformed);
	bytes = Encoded(Deny{DenyReason::Full}, Direction::ToXlive);
	bytes[kFrameHeader + 1] = 9;
	CHECK_EQ(Decode(bytes.data(), bytes.size(), Direction::ToXlive, out, used), DecodeStatus::Malformed);
}

// A stream of every frame, cut at every byte: the reader sees the same frames in order.
void StreamDecodes() {
	for (Direction direction : {Direction::ToBridge, Direction::ToXlive}) {
		std::vector<uint8_t> stream;
		std::vector<std::vector<uint8_t>> expected;
		for (const Sample& s : Samples()) {
			if (s.direction != direction) continue;
			expected.push_back(Encoded(s.frame, direction));
			stream.insert(stream.end(), expected.back().begin(), expected.back().end());
		}
		std::vector<uint8_t> pending;
		size_t next = 0;
		for (uint8_t b : stream) {
			pending.push_back(b);
			Frame out;
			size_t used = 0;
			DecodeStatus status = Decode(pending.data(), pending.size(), direction, out, used);
			if (status == DecodeStatus::NeedMore) continue;
			CHECK_EQ(status, DecodeStatus::Ok);
			CHECK(next < expected.size());
			CHECK(Encoded(out, direction) == expected[next]);
			++next;
			pending.erase(pending.begin(), pending.begin() + used);
		}
		CHECK_EQ(next, expected.size());
		CHECK(pending.empty());
	}
}

void DatagramsRoundTrip() {
	for (const DatagramSample& s : DatagramSamples()) {
		std::vector<uint8_t> bytes;
		EncodeDatagram(s.datagram, bytes);
		CHECK_EQ(bytes.size(), kDatagramHeader + s.datagram.payload.size());
		Datagram back;
		CHECK(DecodeDatagram(bytes.data(), bytes.size(), back));
		CHECK_EQ(back.kind, s.datagram.kind);
		CHECK_EQ(back.seat, s.datagram.seat);
		CHECK_EQ(back.srcPort, s.datagram.srcPort);
		CHECK_EQ(back.dstPort, s.datagram.dstPort);
		CHECK(back.payload == s.datagram.payload);
		for (size_t n = 0; n < kDatagramHeader; ++n) CHECK(!DecodeDatagram(bytes.data(), n, back));
	}
	const uint8_t badKind[] = {0x03, 0, 0, 0, 0, 0};
	Datagram back;
	CHECK(!DecodeDatagram(badKind, sizeof badKind, back));
}

void MatchesGolden() {
	std::ifstream in(sfxt_test::DataPath("link-golden.json"));
	CHECK(in.good());
	nlohmann::json file = nlohmann::json::parse(in, nullptr, false);
	CHECK(!file.is_discarded());
	nlohmann::json now = Golden();
	if (file != now) {
		// Name the first frame that moved, so a failure says which part of the protocol changed.
		for (const char* list : {"frames", "datagrams"}) {
			for (size_t i = 0; i < now[list].size(); ++i) {
				if (i >= file[list].size() || file[list][i] != now[list][i]) {
					std::fprintf(stderr, "golden %s[%zu] %s differs:\n  file %s\n  now  %s\n", list, i,
						now[list][i]["name"].get<std::string>().c_str(),
						i < file[list].size() ? file[list][i].dump().c_str() : "(missing)", now[list][i].dump().c_str());
				}
			}
		}
		CHECK(file == now);
	}
}

} // namespace

int main(int argc, char** argv) {
	if (argc == 3 && std::strcmp(argv[1], "--write-golden") == 0) {
		std::ofstream out(argv[2], std::ios::binary);
		out << Golden().dump(2) << "\n";
		CHECK(out.good());
		std::printf("wrote %s\n", argv[2]);
		return 0;
	}
	RoundTrips();
	BytesByHand();
	TruncatedFails();
	OversizedFails();
	WrongWayFails();
	StreamDecodes();
	DatagramsRoundTrip();
	MatchesGolden();
	std::puts("Link protocol passed");
	return 0;
}
