// An in-memory hub and its links, for xlive unit tests: N members in one process, a manual clock, a scripted delay per
// pair, and the I1 seat and address rules (BUILD_PLAN §2 I1, I2). It plays the part `sfxt-bridge hub` plays (D7), so it
// follows the same rules: lowest free seat or the requested one, a new generation per handout, DENY for a 7th member
// or a duplicate XUID, lines to one seat or every other.
//
// Every frame goes through the real codec (Encode, then Decode on the far side), so a test on the fake also tests the
// bytes. Nothing runs on its own: a test calls Pump() (deliver what is due now) and Advance(ms). Listener callbacks
// run on the pumping thread with the hub unlocked, so a listener may call back into its transport.
#pragma once

#include "ITransport.hxx"
#include "Members.hxx"

#include <algorithm>
#include <array>
#include <cstdint>
#include <iterator>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace xlive::fake {

class FakeHub;

// Scripted conditions on one direction of one pair of seats: frames are delayed, in order, as a stream would be.
struct LinkScript {
	uint32_t delayMs = 0;
};

class FakeTransport : public ITransport {
public:
	explicit FakeTransport(FakeHub& hub) : hub_(hub) {}
	~FakeTransport() override;

	void Start(const link::Hello& hello, ITransportListener* listener) override;
	void Stop() override;
	void SendLine(uint8_t dstSeat, const std::string& utf8) override { SendFrame(link::Frame{link::Line{dstSeat, utf8}}); }
	uint32_t NowMs() const override;

	// Test controls: the link breaks (the member leaves the room, its listener sees OnLinkDown), and comes back with
	// the same HELLO (a new seat generation).
	void BreakLink();
	void Reconnect();
	bool connected() const { return connected_; }

private:
	friend class FakeHub;
	void SendFrame(const link::Frame& frame);
	void DeliverFrame(const std::vector<uint8_t>& bytes);

	FakeHub& hub_;
	ITransportListener* listener_ = nullptr;
	link::Hello hello_;
	bool connected_ = false;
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
	enum class EventKind { LinkUp, LinkDown, Frame };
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
	}

	// The member is gone (BYE, or its link broke): the others see it down.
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
		if (const auto* line = std::get_if<link::Line>(&frame)) {
			for (const Member& m : members_) {
				if (m.transport == t || (line->seat != link::kAllOthers && line->seat != m.seat)) continue;
				SendFrame(m.transport, link::Frame{link::Line{src, line->text}}, Script(src, m.seat).delayMs);
			}
		} else if (std::holds_alternative<link::Bye>(frame)) {
			Disconnect(t, false);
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
		}
	}

	void Forget(FakeTransport* t) {
		std::lock_guard<std::recursive_mutex> hold(lock_);
		for (auto it = queue_.begin(); it != queue_.end();) {
			it = it->second.to == t ? queue_.erase(it) : std::next(it);
		}
		lastFrameDue_.erase(t);
	}

	mutable std::recursive_mutex lock_;
	uint64_t rng_;
	link::RoomNonce roomNonce_{};
	uint32_t now_ = 0;
	uint64_t seq_ = 0;
	std::vector<Member> members_;
	std::array<uint8_t, kMaxMembers> generations_{};
	std::map<std::pair<uint8_t, uint8_t>, LinkScript> scripts_;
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
	SendFrame(link::Frame{link::Bye{}});
	connected_ = false;
	hub_.Forget(this);
	listener_ = nullptr;
}

inline void FakeTransport::BreakLink() { hub_.Disconnect(this, true); }

inline void FakeTransport::Reconnect() { hub_.Connect(this, hello_); }

inline uint32_t FakeTransport::NowMs() const { return hub_.now(); }

inline void FakeTransport::SendFrame(const link::Frame& frame) {
	std::vector<uint8_t> bytes;
	if (!link::Encode(frame, link::Direction::ToBridge, bytes)) return;   // a real link could not send it either
	hub_.FromXlive(this, bytes);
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
	else if (const auto* f = std::get_if<link::Line>(&frame)) l->OnLine(f->seat, f->text);
}

} // namespace xlive::fake
