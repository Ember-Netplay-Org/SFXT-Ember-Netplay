#include "LinkProtocol.hxx"

#include <type_traits>

namespace xlive::link {
namespace {

// Builds one body. A value that cannot be written marks the whole body bad, so Encode can refuse it in one place.
class Writer {
public:
	explicit Writer(std::vector<uint8_t>& out) : out_(out) {}

	void U8(uint8_t v) { out_.push_back(v); }
	void U16(uint16_t v) { Le(v, 2); }
	void U32(uint32_t v) { Le(v, 4); }
	void U64(uint64_t v) { Le(v, 8); }
	void Raw(const void* p, size_t n) {
		auto bytes = static_cast<const uint8_t*>(p);
		out_.insert(out_.end(), bytes, bytes + n);
	}
	void Str(const std::string& s) {
		if (s.size() > kMaxString) { ok_ = false; return; }
		U8(static_cast<uint8_t>(s.size()));
		Raw(s.data(), s.size());
	}
	// A u16 count or length.
	void Count16(size_t n) {
		if (n > 0xFFFF) { ok_ = false; return; }
		U16(static_cast<uint16_t>(n));
	}
	void Fail() { ok_ = false; }
	bool ok() const { return ok_; }

private:
	void Le(uint64_t v, int n) {
		for (int i = 0; i < n; ++i) out_.push_back(static_cast<uint8_t>(v >> (8 * i)));
	}
	std::vector<uint8_t>& out_;
	bool ok_ = true;
};

// Reads one body; any read past the end marks it bad, and Done() also wants every byte used.
class Reader {
public:
	Reader(const uint8_t* p, size_t n) : p_(p), n_(n) {}

	uint8_t U8() { return static_cast<uint8_t>(Le(1)); }
	uint16_t U16() { return static_cast<uint16_t>(Le(2)); }
	uint32_t U32() { return static_cast<uint32_t>(Le(4)); }
	uint64_t U64() { return Le(8); }
	void Raw(void* out, size_t n) {
		if (!Take(n)) { std::memset(out, 0, n); return; }
		std::memcpy(out, p_ + at_ - n, n);
	}
	std::string Str() {
		size_t n = U8();
		if (!Take(n)) return {};
		return std::string(reinterpret_cast<const char*>(p_ + at_ - n), n);
	}
	std::vector<uint8_t> Bytes(size_t n) {
		if (!Take(n)) return {};
		return std::vector<uint8_t>(p_ + at_ - n, p_ + at_);
	}
	std::vector<uint8_t> Rest() { return Bytes(n_ - at_); }
	bool ok() const { return ok_; }
	bool Done() const { return ok_ && at_ == n_; }

private:
	bool Take(size_t n) {
		if (!ok_ || n > n_ - at_) { ok_ = false; return false; }
		at_ += n;
		return true;
	}
	uint64_t Le(int n) {
		if (!Take(static_cast<size_t>(n))) return 0;
		uint64_t v = 0;
		for (int i = 0; i < n; ++i) v |= static_cast<uint64_t>(p_[at_ - n + i]) << (8 * i);
		return v;
	}
	const uint8_t* p_;
	size_t n_;
	size_t at_ = 0;
	bool ok_ = true;
};

void Put(Writer& w, const IN_ADDR& ina) { w.Raw(&ina, sizeof ina); }
void Put(Writer& w, const XNADDR& xna) { w.Raw(&xna, sizeof xna); }
void Get(Reader& r, IN_ADDR& ina) { r.Raw(&ina, sizeof ina); }
void Get(Reader& r, XNADDR& xna) { r.Raw(&xna, sizeof xna); }

void PutRecord(Writer& w, const SessionRecord& s) {
	w.Raw(s.xnkid.ab, sizeof s.xnkid.ab);
	w.Raw(s.xnkey.ab, sizeof s.xnkey.ab);
	w.U32(s.flags);
	w.U32(s.maxPublic);
	w.U32(s.maxPrivate);
	w.U32(s.filledPublic);
	w.U32(s.filledPrivate);
	w.U32(s.startCount);
	w.U8(s.qosEnabled ? 1 : 0);
	w.Count16(s.qos.size());
	w.Raw(s.qos.data(), s.qos.size());
	w.Count16(s.contexts.size());
	for (const SessionContext& c : s.contexts) {
		w.U32(c.id);
		w.U32(c.value);
	}
	w.Count16(s.properties.size());
	for (const SessionProperty& p : s.properties) {
		w.U32(p.id);
		w.U8(p.type);
		w.Count16(p.value.size());
		w.Raw(p.value.data(), p.value.size());
	}
}

void GetRecord(Reader& r, SessionRecord& s) {
	r.Raw(s.xnkid.ab, sizeof s.xnkid.ab);
	r.Raw(s.xnkey.ab, sizeof s.xnkey.ab);
	s.flags = r.U32();
	s.maxPublic = r.U32();
	s.maxPrivate = r.U32();
	s.filledPublic = r.U32();
	s.filledPrivate = r.U32();
	s.startCount = r.U32();
	s.qosEnabled = r.U8() != 0;
	s.qos = r.Bytes(r.U16());
	// Counts come from the wire: the loops stop at the first short read (which fails the frame) rather than trusting
	// them, so a lying count cannot make them allocate more than the frame holds.
	s.contexts.clear();
	for (uint16_t n = r.U16(); n > 0 && r.ok(); --n) {
		SessionContext c;
		c.id = r.U32();
		c.value = r.U32();
		s.contexts.push_back(c);
	}
	s.properties.clear();
	for (uint16_t n = r.U16(); n > 0 && r.ok(); --n) {
		SessionProperty p;
		p.id = r.U32();
		p.type = r.U8();
		p.value = r.Bytes(r.U16());
		s.properties.push_back(std::move(p));
	}
}

void Body(Writer& w, const Hello& f) {
	w.U16(f.version);
	w.U32(f.pid);
	w.U8(f.requestedSeat);
	w.U16(f.portBase);
	w.U64(f.xuid);
	w.Str(f.name);
}
void Body(Writer& w, const Seat& f) {
	w.U8(f.seat);
	w.U8(f.gen);
	Put(w, f.ina);
	Put(w, f.xnaddr);
	w.Raw(f.roomNonce.data(), f.roomNonce.size());
}
void Body(Writer& w, const Member& f) {
	w.U8(f.seat);
	w.U8(f.gen);
	w.U8(f.up ? 1 : 0);
	Put(w, f.ina);
	Put(w, f.xnaddr);
	w.U64(f.xuid);
	w.U16(f.rttMs);
	w.Str(f.name);
}
void Body(Writer& w, const Deny& f) { w.U8(static_cast<uint8_t>(f.reason)); }
void Body(Writer& w, const TcpOpen& f) {
	w.U32(f.conn);
	w.U16(f.srcPort);
	w.U8(f.dstSeat);
	w.U16(f.dstPort);
}
void Body(Writer& w, const TcpIncoming& f) {
	w.U32(f.conn);
	w.U8(f.srcSeat);
	w.U8(f.srcGen);
	w.U16(f.srcPort);
	w.U16(f.dstPort);
}
void Body(Writer& w, const TcpControl& f) { w.U32(f.conn); }
void Body(Writer& w, const TcpData& f) {
	if (f.bytes.size() > kMaxTcpChunk) w.Fail();
	w.U32(f.conn);
	w.Raw(f.bytes.data(), f.bytes.size());
}
void Body(Writer& w, const SessionPut& f) { PutRecord(w, f.record); }
void Body(Writer& w, const Session& f) {
	w.U8(f.hostSeat);
	PutRecord(w, f.record);
}
void Body(Writer& w, const Line& f) {
	w.U8(f.seat);
	w.Raw(f.text.data(), f.text.size());
}
void Body(Writer&, const Bye&) {}
void Body(Writer& w, const SessionDel& f, Direction direction) {
	// The one body whose shape depends on the direction.
	if (direction == Direction::ToXlive) w.U8(f.hostSeat);
	w.Raw(f.xnkid.ab, sizeof f.xnkid.ab);
}
template <typename T>
void Body(Writer& w, const T& f, Direction) { Body(w, f); }

bool DecodeBody(FrameType type, Direction direction, Reader& r, Frame& out) {
	switch (type) {
	case FrameType::Hello: {
		Hello f;
		f.version = r.U16();
		f.pid = r.U32();
		f.requestedSeat = r.U8();
		f.portBase = r.U16();
		f.xuid = r.U64();
		f.name = r.Str();
		out = std::move(f);
		break;
	}
	case FrameType::Seat: {
		Seat f;
		f.seat = r.U8();
		f.gen = r.U8();
		Get(r, f.ina);
		Get(r, f.xnaddr);
		r.Raw(f.roomNonce.data(), f.roomNonce.size());
		out = f;
		break;
	}
	case FrameType::Member: {
		Member f;
		f.seat = r.U8();
		f.gen = r.U8();
		uint8_t up = r.U8();
		if (up > 1) return false;
		f.up = up == 1;
		Get(r, f.ina);
		Get(r, f.xnaddr);
		f.xuid = r.U64();
		f.rttMs = r.U16();
		f.name = r.Str();
		out = std::move(f);
		break;
	}
	case FrameType::Deny: {
		uint8_t reason = r.U8();
		if (reason < static_cast<uint8_t>(DenyReason::Full) || reason > static_cast<uint8_t>(DenyReason::Version)) return false;
		out = Deny{static_cast<DenyReason>(reason)};
		break;
	}
	case FrameType::TcpOpen: {
		TcpOpen f;
		f.conn = r.U32();
		f.srcPort = r.U16();
		f.dstSeat = r.U8();
		f.dstPort = r.U16();
		out = f;
		break;
	}
	case FrameType::TcpIncoming: {
		TcpIncoming f;
		f.conn = r.U32();
		f.srcSeat = r.U8();
		f.srcGen = r.U8();
		f.srcPort = r.U16();
		f.dstPort = r.U16();
		out = f;
		break;
	}
	case FrameType::TcpAccepted:
	case FrameType::TcpRefused:
	case FrameType::TcpFin:
	case FrameType::TcpReset:
		out = TcpControl{static_cast<TcpSignal>(type), r.U32()};
		break;
	case FrameType::TcpData: {
		TcpData f;
		f.conn = r.U32();
		f.bytes = r.Rest();
		if (f.bytes.size() > kMaxTcpChunk) return false;
		out = std::move(f);
		break;
	}
	case FrameType::SessionPut: {
		SessionPut f;
		GetRecord(r, f.record);
		out = std::move(f);
		break;
	}
	case FrameType::Session: {
		Session f;
		f.hostSeat = r.U8();
		GetRecord(r, f.record);
		out = std::move(f);
		break;
	}
	case FrameType::SessionDel: {
		SessionDel f;
		if (direction == Direction::ToXlive) f.hostSeat = r.U8();
		r.Raw(f.xnkid.ab, sizeof f.xnkid.ab);
		out = f;
		break;
	}
	case FrameType::Line: {
		Line f;
		f.seat = r.U8();
		std::vector<uint8_t> text = r.Rest();
		f.text.assign(text.begin(), text.end());
		out = std::move(f);
		break;
	}
	case FrameType::Bye:
		out = Bye{};
		break;
	}
	return r.Done();
}

bool Known(uint8_t type) {
	switch (static_cast<FrameType>(type)) {
	case FrameType::Hello: case FrameType::Seat: case FrameType::Member: case FrameType::Deny:
	case FrameType::TcpOpen: case FrameType::TcpIncoming: case FrameType::TcpAccepted: case FrameType::TcpRefused:
	case FrameType::TcpData: case FrameType::TcpFin: case FrameType::TcpReset:
	case FrameType::SessionPut: case FrameType::Session: case FrameType::SessionDel:
	case FrameType::Line: case FrameType::Bye:
		return true;
	}
	return false;
}

uint32_t ReadU32(const uint8_t* p) {
	return static_cast<uint32_t>(p[0]) | static_cast<uint32_t>(p[1]) << 8 | static_cast<uint32_t>(p[2]) << 16 |
		static_cast<uint32_t>(p[3]) << 24;
}

} // namespace

FrameType TypeOf(const Frame& frame) {
	return std::visit([](const auto& f) -> FrameType {
		using T = std::decay_t<decltype(f)>;
		if constexpr (std::is_same_v<T, Hello>) return FrameType::Hello;
		else if constexpr (std::is_same_v<T, Seat>) return FrameType::Seat;
		else if constexpr (std::is_same_v<T, Member>) return FrameType::Member;
		else if constexpr (std::is_same_v<T, Deny>) return FrameType::Deny;
		else if constexpr (std::is_same_v<T, TcpOpen>) return FrameType::TcpOpen;
		else if constexpr (std::is_same_v<T, TcpIncoming>) return FrameType::TcpIncoming;
		else if constexpr (std::is_same_v<T, TcpControl>) return static_cast<FrameType>(f.signal);
		else if constexpr (std::is_same_v<T, TcpData>) return FrameType::TcpData;
		else if constexpr (std::is_same_v<T, SessionPut>) return FrameType::SessionPut;
		else if constexpr (std::is_same_v<T, Session>) return FrameType::Session;
		else if constexpr (std::is_same_v<T, SessionDel>) return FrameType::SessionDel;
		else if constexpr (std::is_same_v<T, Line>) return FrameType::Line;
		else return FrameType::Bye;
	}, frame);
}

bool Allowed(FrameType type, Direction direction) {
	switch (type) {
	case FrameType::Hello:
	case FrameType::TcpOpen:
	case FrameType::SessionPut:
	case FrameType::Bye:
		return direction == Direction::ToBridge;
	case FrameType::Seat:
	case FrameType::Member:
	case FrameType::Deny:
	case FrameType::TcpIncoming:
	case FrameType::Session:
		return direction == Direction::ToXlive;
	case FrameType::TcpAccepted:
	case FrameType::TcpRefused:
	case FrameType::TcpData:
	case FrameType::TcpFin:
	case FrameType::TcpReset:
	case FrameType::SessionDel:
	case FrameType::Line:
		return true;
	}
	return false;
}

bool Encode(const Frame& frame, Direction direction, std::vector<uint8_t>& out) {
	FrameType type = TypeOf(frame);
	if (!Allowed(type, direction)) return false;
	size_t start = out.size();
	out.resize(start + kFrameHeader);
	Writer w(out);
	w.U8(static_cast<uint8_t>(type));
	std::visit([&](const auto& f) { Body(w, f, direction); }, frame);
	size_t n = out.size() - start - kFrameHeader;
	if (!w.ok() || n > kMaxFrame) {
		out.resize(start);
		return false;
	}
	for (size_t i = 0; i < kFrameHeader; ++i) out[start + i] = static_cast<uint8_t>(n >> (8 * i));
	return true;
}

DecodeStatus Decode(const uint8_t* data, size_t size, Direction direction, Frame& out, size_t& consumed) {
	consumed = 0;
	if (size < kFrameHeader) return DecodeStatus::NeedMore;
	uint32_t n = ReadU32(data);
	if (n == 0 || n > kMaxFrame) return DecodeStatus::Oversized;
	if (size - kFrameHeader < n) return DecodeStatus::NeedMore;
	uint8_t type = data[kFrameHeader];
	if (!Known(type) || !Allowed(static_cast<FrameType>(type), direction)) return DecodeStatus::Malformed;
	Reader r(data + kFrameHeader + 1, n - 1);
	if (!DecodeBody(static_cast<FrameType>(type), direction, r, out)) return DecodeStatus::Malformed;
	consumed = kFrameHeader + n;
	return DecodeStatus::Ok;
}

void EncodeDatagram(const Datagram& d, std::vector<uint8_t>& out) {
	Writer w(out);
	w.U8(static_cast<uint8_t>(d.kind));
	w.U8(d.seat);
	w.U16(d.srcPort);
	w.U16(d.dstPort);
	w.Raw(d.payload.data(), d.payload.size());
}

bool DecodeDatagram(const uint8_t* data, size_t size, Datagram& out) {
	if (size < kDatagramHeader) return false;
	uint8_t kind = data[0];
	if (kind > static_cast<uint8_t>(DatagramKind::Udp)) return false;
	Reader r(data, size);
	out.kind = static_cast<DatagramKind>(r.U8());
	out.seat = r.U8();
	out.srcPort = r.U16();
	out.dstPort = r.U16();
	out.payload = r.Rest();
	return true;
}

} // namespace xlive::link
