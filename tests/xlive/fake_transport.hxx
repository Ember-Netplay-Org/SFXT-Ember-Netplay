// An in-memory hub and its links, for xlive unit tests: N members in one process, a manual clock, scripted delay,
// loss and TCP splits, and the I1 seat and address rules (BUILD_PLAN §2 I1, I2). It plays the part `sfxt-bridge hub`
// plays in the game (D7), so it follows the same rules: lowest free seat or the requested one, a new generation per
// handout, DENY for a 7th member or a duplicate XUID, sessions stored per (seat, xnkid) and broadcast to everyone.
//
// Every frame and datagram goes through the real codec (Encode, then Decode on the far side), so a test on the fake
// also tests the bytes. Nothing runs on its own: a test calls Pump() (deliver what is due now) and Advance(ms).
// Listener callbacks run on the pumping thread with the hub unlocked, so a listener may call back into its transport.
#pragma once

#include "ITransport.hxx"
#include "Members.hxx"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace xlive::fake {

class FakeHub;

// Scripted conditions on one direction of one pair of seats. Datagrams can be lost and reordered by the delay; TCP
// and the other frames are only delayed, in order, as a stream would be.
struct LinkScript {
	uint32_t delayMs = 0;
	uint32_t dropEvery = 0;     // drop datagram n when n % dropEvery == 0 (n counts from 1 per link)
	uint32_t lossPercent = 0;   // and/or drop this share of datagrams, from the hub's seeded generator
};

class FakeTransport : public ITransport {
public:
	explicit FakeTransport(FakeHub& hub) : hub_(hub) {}
	~FakeTransport() override;

	void Start(const link::Hello& hello, ITransportListener* listener) override;
	void Stop() override;

	void TcpOpen(const link::TcpOpen& f) override { Send(link::Frame{f}); }
	void TcpAccept(uint32_t conn) override { Send(link::Frame{link::TcpControl{link::TcpSignal::Accepted, conn}}); }
	void TcpRefuse(uint32_t conn) override { Send(link::Frame{link::TcpControl{link::TcpSignal::Refused, conn}}); }
	void TcpData(uint32_t conn, const uint8_t* bytes, size_t size) override {
		for (size_t at = 0; at < size; at += link::kMaxTcpChunk) {
			size_t n = (std::min)(size - at, link::kMaxTcpChunk);
			Send(link::Frame{link::TcpData{conn, std::vector<uint8_t>(bytes + at, bytes + at + n)}});
		}
	}
	void TcpFin(uint32_t conn) override { Send(link::Frame{link::TcpControl{link::TcpSignal::Fin, conn}}); }
	void TcpReset(uint32_t conn) override { Send(link::Frame{link::TcpControl{link::TcpSignal::Reset, conn}}); }
	void SessionPut(const link::SessionRecord& record) override { Send(link::Frame{link::SessionPut{record}}); }
	void SessionDel(const XNKID& xnkid) override { Send(link::Frame{link::SessionDel{0, xnkid}}); }
	void SendLine(uint8_t dstSeat, const std::string& utf8) override { Send(link::Frame{link::Line{dstSeat, utf8}}); }
	void SendDatagram(link::DatagramKind kind, uint8_t dstSeat, uint16_t srcPort, uint16_t dstPort, const uint8_t* payload,
		size_t size) override;
	uint32_t NowMs() const override;

	// Test controls: the link breaks (the member leaves the room, its listener sees OnLinkDown), and comes back with
	// the same HELLO (a new seat generation).
	void BreakLink();
	void Reconnect();
	bool connected() const { return connected_; }
	uint32_t registerEchoes() const { return registerEchoes_; }

private:
	friend class FakeHub;
	void Send(const link::Frame& frame);
	void DeliverFrame(const std::vector<uint8_t>& bytes);
	void DeliverDatagram(const std::vector<uint8_t>& bytes);

	FakeHub& hub_;
	ITransportListener* listener_ = nullptr;
	link::Hello hello_;
	bool connected_ = false;
	uint32_t registerEchoes_ = 0;
};

class FakeHub {
public:
	explicit FakeHub(uint64_t seed = 1) : rng_(seed) {
		for (uint8_t& b : roomNonce_) b = static_cast<uint8_t>(Next());
	}

	const link::RoomNonce& roomNonce() const { return roomNonce_; }
	uint32_t now() const {
		std::lock_guard<std::recursive_mutex> hold(lock_);
		return now_;
	}

	void SetLink(uint8_t srcSeat, uint8_t dstSeat, LinkScript script) {
		std::lock_guard<std::recursive_mutex> hold(lock_);
		scripts_[{srcSeat, dstSeat}] = script;
	}
	// Splits every relayed TCP_DATA into chunks of at most this many bytes (0 = as sent).
	void SetTcpSplit(size_t maxChunk) {
		std::lock_guard<std::recursive_mutex> hold(lock_);
		tcpSplit_ = maxChunk;
	}
	// A new rtt for a member: every member gets a MEMBER update, as the bridge sends one on a change of 2 ms or more.
	void SetRtt(uint8_t seat, uint16_t rttMs) {
		std::lock_guard<std::recursive_mutex> hold(lock_);
		if (Member* m = BySeat(seat)) {
			m->rttMs = rttMs;
			Broadcast(nullptr, MemberFrame(*m));
		}
	}

	// Delivers everything due by now, including what the deliveries cause.
	void Pump() {
		for (;;) {
			Event event;
			{
				std::lock_guard<std::recursive_mutex> hold(lock_);
				auto next = queue_.begin();
				if (next == queue_.end() || next->first.first > now_) return;
				event = std::move(next->second);
				queue_.erase(next);
			}
			Deliver(event);
		}
	}
	void Advance(uint32_t ms) {
		for (uint32_t step = 0; step < ms; ++step) {
			{
				std::lock_guard<std::recursive_mutex> hold(lock_);
				++now_;
			}
			Pump();
		}
	}

	// Seats in use, for checks.
	std::vector<uint8_t> Seats() const {
		std::lock_guard<std::recursive_mutex> hold(lock_);
		std::vector<uint8_t> seats;
		for (const Member& m : members_) seats.push_back(m.seat);
		return seats;
	}
	size_t SessionCount() const {
		std::lock_guard<std::recursive_mutex> hold(lock_);
		return sessions_.size();
	}

private:
	friend class FakeTransport;

	struct Member {
		FakeTransport* transport = nullptr;
		uint8_t seat = 0;
		uint8_t gen = 0;
		uint64_t xuid = 0;
		std::string name;
		uint16_t rttMs = link::kRttUnknown;
	};
	// One virtual TCP connection: the opener's id on its link and the bridge's id on the other.
	struct Conn {
		FakeTransport* opener = nullptr;
		uint32_t openerConn = 0;
		FakeTransport* accepter = nullptr;
		uint32_t accepterConn = 0;
	};
	enum class EventKind { LinkUp, LinkDown, Frame, Datagram };
	struct Event {
		EventKind kind = EventKind::Frame;
		FakeTransport* to = nullptr;
		std::vector<uint8_t> bytes;
	};

	uint64_t Next() {
		// splitmix64: deterministic per seed, as the I7 impairment model draws.
		uint64_t z = (rng_ += 0x9E3779B97F4A7C15ull);
		z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
		z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
		return z ^ (z >> 31);
	}

	Member* BySeat(uint8_t seat) {
		for (Member& m : members_) {
			if (m.seat == seat) return &m;
		}
		return nullptr;
	}
	Member* ByTransport(const FakeTransport* t) {
		for (Member& m : members_) {
			if (m.transport == t) return &m;
		}
		return nullptr;
	}
	LinkScript Script(uint8_t src, uint8_t dst) const {
		auto it = scripts_.find({src, dst});
		return it == scripts_.end() ? LinkScript{} : it->second;
	}

	link::Member MemberFrame(const Member& m) const {
		link::Member f;
		f.seat = m.seat;
		f.gen = m.gen;
		f.up = true;
		f.ina = MemberInAddr(m.seat, m.gen);
		f.xnaddr = MemberXnAddr(m.seat, m.gen, roomNonce_);
		f.xuid = m.xuid;
		f.rttMs = m.rttMs;
		f.name = m.name;
		return f;
	}

	void Enqueue(uint32_t due, Event event) { queue_.emplace(std::make_pair(due, seq_++), std::move(event)); }
	// A frame to one link, after delayMs, never before an earlier frame to that link (a stream keeps order).
	void SendFrame(FakeTransport* to, const link::Frame& frame, uint32_t delayMs = 0) {
		Event event;
		event.kind = EventKind::Frame;
		event.to = to;
		bool encoded = link::Encode(frame, link::Direction::ToXlive, event.bytes);
		(void)encoded;   // the hub only builds frames that fit
		uint32_t& last = lastFrameDue_[to];
		last = (std::max)(last, now_ + delayMs);
		Enqueue(last, std::move(event));
	}
	void Broadcast(const FakeTransport* except, const link::Frame& frame) {
		for (const Member& m : members_) {
			if (m.transport != except) SendFrame(m.transport, frame);
		}
	}

	void Connect(FakeTransport* t, const link::Hello& hello) {
		std::lock_guard<std::recursive_mutex> hold(lock_);
		Enqueue(now_, Event{EventKind::LinkUp, t, {}});
		std::optional<link::DenyReason> deny;
		bool duplicate = false;
		for (const Member& m : members_) duplicate = duplicate || m.xuid == hello.xuid;
		if (hello.version != link::kVersion) deny = link::DenyReason::Version;
		else if (duplicate) deny = link::DenyReason::DuplicateXuid;
		else if (members_.size() >= static_cast<size_t>(kMaxMembers)) deny = link::DenyReason::Full;
		if (deny) {
			SendFrame(t, link::Frame{link::Deny{*deny}});
			Enqueue(now_, Event{EventKind::LinkDown, t, {}});
			return;
		}
		uint8_t seat = 0;
		if (hello.requestedSeat < kMaxMembers && !BySeat(hello.requestedSeat)) {
			seat = hello.requestedSeat;
		} else {
			while (BySeat(seat)) ++seat;
		}
		uint8_t& gen = generations_[seat];
		gen = gen == 255 ? kMinGen : static_cast<uint8_t>(gen + 1);
		Member m;
		m.transport = t;
		m.seat = seat;
		m.gen = gen;
		m.xuid = hello.xuid;
		m.name = hello.name;
		members_.push_back(m);

		link::Seat s;
		s.seat = seat;
		s.gen = gen;
		s.ina = MemberInAddr(seat, gen);
		s.xnaddr = MemberXnAddr(seat, gen, roomNonce_);
		s.roomNonce = roomNonce_;
		SendFrame(t, link::Frame{s});
		for (const Member& other : members_) SendFrame(t, link::Frame{MemberFrame(other)});
		Broadcast(t, link::Frame{MemberFrame(m)});
		for (const auto& entry : sessions_) {
			SendFrame(t, link::Frame{link::Session{entry.first.first, entry.second}});
		}
	}

	// The member is gone (BYE, or its link broke): the others see it down, its connections reset, its sessions go.
	void Disconnect(FakeTransport* t, bool linkDown) {
		std::lock_guard<std::recursive_mutex> hold(lock_);
		Member* m = ByTransport(t);
		if (linkDown) Enqueue(now_, Event{EventKind::LinkDown, t, {}});
		if (!m) return;
		Member gone = *m;
		members_.erase(members_.begin() + (m - members_.data()));
		link::Member down = MemberFrame(gone);
		down.up = false;
		Broadcast(t, link::Frame{down});
		for (auto it = conns_.begin(); it != conns_.end();) {
			const Conn& c = it->second;
			if (c.opener == t) {
				SendFrame(c.accepter, link::Frame{link::TcpControl{link::TcpSignal::Reset, c.accepterConn}});
			} else if (c.accepter == t) {
				SendFrame(c.opener, link::Frame{link::TcpControl{link::TcpSignal::Reset, c.openerConn}});
			} else {
				++it;
				continue;
			}
			it = conns_.erase(it);
		}
		for (auto it = sessions_.begin(); it != sessions_.end();) {
			if (it->first.first != gone.seat) { ++it; continue; }
			Broadcast(t, link::Frame{link::SessionDel{gone.seat, it->second.xnkid}});
			it = sessions_.erase(it);
		}
	}

	void FromXlive(FakeTransport* t, const std::vector<uint8_t>& bytes) {
		std::lock_guard<std::recursive_mutex> hold(lock_);
		link::Frame frame;
		size_t used = 0;
		if (link::Decode(bytes.data(), bytes.size(), link::Direction::ToBridge, frame, used) != link::DecodeStatus::Ok ||
			used != bytes.size()) {
			Disconnect(t, true);   // a real bridge closes a link that sends garbage
			return;
		}
		Member* from = ByTransport(t);
		if (!from) return;
		const uint8_t src = from->seat;
		if (const auto* open = std::get_if<link::TcpOpen>(&frame)) {
			Member* to = BySeat(open->dstSeat);
			if (!to) {
				SendFrame(t, link::Frame{link::TcpControl{link::TcpSignal::Refused, open->conn}});
				return;
			}
			uint32_t bridgeConn = link::kBridgeConnBit | nextConn_++;
			conns_[bridgeConn] = Conn{t, open->conn, to->transport, bridgeConn};
			SendFrame(to->transport, link::Frame{link::TcpIncoming{bridgeConn, src, from->gen, open->srcPort, open->dstPort}},
				Script(src, to->seat).delayMs);
		} else if (const auto* control = std::get_if<link::TcpControl>(&frame)) {
			Relay(t, src, control->conn, [&](uint32_t peerConn) {
				return link::Frame{link::TcpControl{control->signal, peerConn}};
			}, control->signal == link::TcpSignal::Refused || control->signal == link::TcpSignal::Reset);
		} else if (const auto* data = std::get_if<link::TcpData>(&frame)) {
			size_t chunk = tcpSplit_ ? tcpSplit_ : data->bytes.size();
			for (size_t at = 0; at < data->bytes.size(); at += chunk) {
				size_t n = (std::min)(chunk, data->bytes.size() - at);
				std::vector<uint8_t> piece(data->bytes.begin() + at, data->bytes.begin() + at + n);
				Relay(t, src, data->conn, [&](uint32_t peerConn) { return link::Frame{link::TcpData{peerConn, piece}}; }, false);
			}
		} else if (const auto* put = std::get_if<link::SessionPut>(&frame)) {
			sessions_[{src, Key(put->record.xnkid)}] = put->record;
			Broadcast(nullptr, link::Frame{link::Session{src, put->record}});
		} else if (const auto* del = std::get_if<link::SessionDel>(&frame)) {
			sessions_.erase({src, Key(del->xnkid)});
			Broadcast(nullptr, link::Frame{link::SessionDel{src, del->xnkid}});
		} else if (const auto* line = std::get_if<link::Line>(&frame)) {
			for (const Member& m : members_) {
				if (m.transport == t || (line->seat != link::kAllOthers && line->seat != m.seat)) continue;
				SendFrame(m.transport, link::Frame{link::Line{src, line->text}}, Script(src, m.seat).delayMs);
			}
		} else if (std::holds_alternative<link::Bye>(frame)) {
			Disconnect(t, false);
		}
	}

	// Sends a TCP frame on to the other end of conn; close = the connection ends with it.
	template <typename Make>
	void Relay(FakeTransport* from, uint8_t src, uint32_t conn, Make make, bool close) {
		for (auto it = conns_.begin(); it != conns_.end(); ++it) {
			Conn& c = it->second;
			FakeTransport* to = nullptr;
			uint32_t peerConn = 0;
			if (c.opener == from && c.openerConn == conn) {
				to = c.accepter;
				peerConn = c.accepterConn;
			} else if (c.accepter == from && c.accepterConn == conn) {
				to = c.opener;
				peerConn = c.openerConn;
			} else {
				continue;
			}
			Member* dst = ByTransport(to);
			SendFrame(to, make(peerConn), dst ? Script(src, dst->seat).delayMs : 0);
			if (close) conns_.erase(it);
			return;
		}
	}

	void DatagramFromXlive(FakeTransport* t, const std::vector<uint8_t>& bytes) {
		std::lock_guard<std::recursive_mutex> hold(lock_);
		link::Datagram d;
		if (!link::DecodeDatagram(bytes.data(), bytes.size(), d)) return;
		Member* from = ByTransport(t);
		if (!from) return;
		if (d.kind == link::DatagramKind::Register) {
			Event echo{EventKind::Datagram, t, bytes};
			Enqueue(now_, std::move(echo));
			return;
		}
		const uint8_t dst = d.seat;
		d.seat = from->seat;
		for (const Member& m : members_) {
			if (m.transport == t || (dst != link::kAllOthers && dst != m.seat)) continue;
			LinkScript script = Script(from->seat, m.seat);
			uint32_t& n = datagramCounts_[{from->seat, m.seat}];
			++n;
			if (script.dropEvery && n % script.dropEvery == 0) continue;
			if (script.lossPercent && Next() % 100 < script.lossPercent) continue;
			Event event{EventKind::Datagram, m.transport, {}};
			link::EncodeDatagram(d, event.bytes);
			Enqueue(now_ + script.delayMs, std::move(event));
		}
	}

	void Deliver(const Event& event) {
		switch (event.kind) {
		case EventKind::LinkUp:
			event.to->connected_ = true;
			if (event.to->listener_) event.to->listener_->OnLinkUp();
			break;
		case EventKind::LinkDown:
			event.to->connected_ = false;
			if (event.to->listener_) event.to->listener_->OnLinkDown();
			break;
		case EventKind::Frame:
			event.to->DeliverFrame(event.bytes);
			break;
		case EventKind::Datagram:
			event.to->DeliverDatagram(event.bytes);
			break;
		}
	}

	void Forget(FakeTransport* t) {
		std::lock_guard<std::recursive_mutex> hold(lock_);
		for (auto it = queue_.begin(); it != queue_.end();) {
			it = it->second.to == t ? queue_.erase(it) : std::next(it);
		}
		lastFrameDue_.erase(t);
	}

	static uint64_t Key(const XNKID& id) {
		uint64_t k = 0;
		std::memcpy(&k, id.ab, sizeof k);
		return k;
	}

	mutable std::recursive_mutex lock_;
	uint64_t rng_;
	link::RoomNonce roomNonce_{};
	uint32_t now_ = 0;
	uint64_t seq_ = 0;
	size_t tcpSplit_ = 0;
	uint32_t nextConn_ = 1;
	std::vector<Member> members_;
	std::array<uint8_t, kMaxMembers> generations_{};
	std::map<std::pair<uint8_t, uint8_t>, LinkScript> scripts_;
	std::map<std::pair<uint8_t, uint8_t>, uint32_t> datagramCounts_;
	std::map<uint32_t, Conn> conns_;
	std::map<std::pair<uint8_t, uint64_t>, link::SessionRecord> sessions_;
	std::map<std::pair<uint32_t, uint64_t>, Event> queue_;   // by (due, order sent)
	std::map<const FakeTransport*, uint32_t> lastFrameDue_;
};

inline FakeTransport::~FakeTransport() {
	hub_.Disconnect(this, false);   // nothing to do when it already left
	hub_.Forget(this);
}

inline void FakeTransport::Start(const link::Hello& hello, ITransportListener* listener) {
	hello_ = hello;
	listener_ = listener;
	hub_.Connect(this, hello_);
}

inline void FakeTransport::Stop() {
	Send(link::Frame{link::Bye{}});
	connected_ = false;
	hub_.Forget(this);
	listener_ = nullptr;
}

inline void FakeTransport::BreakLink() { hub_.Disconnect(this, true); }

inline void FakeTransport::Reconnect() { hub_.Connect(this, hello_); }

inline uint32_t FakeTransport::NowMs() const { return hub_.now(); }

inline void FakeTransport::Send(const link::Frame& frame) {
	std::vector<uint8_t> bytes;
	if (!link::Encode(frame, link::Direction::ToBridge, bytes)) return;   // a real link could not send it either
	hub_.FromXlive(this, bytes);
}

inline void FakeTransport::SendDatagram(link::DatagramKind kind, uint8_t dstSeat, uint16_t srcPort, uint16_t dstPort,
	const uint8_t* payload, size_t size) {
	link::Datagram d;
	d.kind = kind;
	d.seat = dstSeat;
	d.srcPort = srcPort;
	d.dstPort = dstPort;
	d.payload.assign(payload, payload + size);
	std::vector<uint8_t> bytes;
	link::EncodeDatagram(d, bytes);
	hub_.DatagramFromXlive(this, bytes);
}

inline void FakeTransport::DeliverFrame(const std::vector<uint8_t>& bytes) {
	link::Frame frame;
	size_t used = 0;
	if (link::Decode(bytes.data(), bytes.size(), link::Direction::ToXlive, frame, used) != link::DecodeStatus::Ok) return;
	ITransportListener* l = listener_;
	if (!l) return;
	if (const auto* f = std::get_if<link::Seat>(&frame)) l->OnSeat(*f);
	else if (const auto* f = std::get_if<link::Member>(&frame)) l->OnMember(*f);
	else if (const auto* f = std::get_if<link::Deny>(&frame)) l->OnDeny(f->reason);
	else if (const auto* f = std::get_if<link::TcpIncoming>(&frame)) l->OnTcpIncoming(*f);
	else if (const auto* f = std::get_if<link::TcpData>(&frame)) l->OnTcpData(f->conn, f->bytes.data(), f->bytes.size());
	else if (const auto* f = std::get_if<link::Session>(&frame)) l->OnSession(f->hostSeat, f->record);
	else if (const auto* f = std::get_if<link::SessionDel>(&frame)) l->OnSessionDel(f->hostSeat, f->xnkid);
	else if (const auto* f = std::get_if<link::Line>(&frame)) l->OnLine(f->seat, f->text);
	else if (const auto* f = std::get_if<link::TcpControl>(&frame)) {
		switch (f->signal) {
		case link::TcpSignal::Accepted: l->OnTcpAccepted(f->conn); break;
		case link::TcpSignal::Refused: l->OnTcpRefused(f->conn); break;
		case link::TcpSignal::Fin: l->OnTcpFin(f->conn); break;
		case link::TcpSignal::Reset: l->OnTcpReset(f->conn); break;
		}
	}
}

inline void FakeTransport::DeliverDatagram(const std::vector<uint8_t>& bytes) {
	link::Datagram d;
	if (!link::DecodeDatagram(bytes.data(), bytes.size(), d)) return;
	if (d.kind == link::DatagramKind::Register) {
		++registerEchoes_;
		return;
	}
	if (listener_) listener_->OnDatagram(d.kind, d.seat, d.srcPort, d.dstPort, d.payload.data(), d.payload.size());
}

} // namespace xlive::fake
