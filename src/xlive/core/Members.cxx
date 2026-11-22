#include "Members.hxx"

#include <algorithm>

namespace xlive {
namespace {

bool SameAddr(IN_ADDR a, IN_ADDR b) { return a.s_addr == b.s_addr; }

} // namespace

IN_ADDR MemberInAddr(uint8_t seat, uint8_t gen) {
	IN_ADDR ina{};
	ina.S_un.S_un_b.s_b1 = 0;
	ina.S_un.S_un_b.s_b2 = 0;
	ina.S_un.S_un_b.s_b3 = gen;
	ina.S_un.S_un_b.s_b4 = static_cast<uint8_t>(seat + 1);
	return ina;
}

std::optional<SeatGen> DecodeMemberInAddr(IN_ADDR ina) {
	const auto& b = ina.S_un.S_un_b;
	if (b.s_b1 != 0 || b.s_b2 != 0 || b.s_b3 < kMinGen || b.s_b4 < 1 || b.s_b4 > kMaxMembers) return std::nullopt;
	return SeatGen{static_cast<uint8_t>(b.s_b4 - 1), b.s_b3};
}

XNADDR MemberXnAddr(uint8_t seat, uint8_t gen, const link::RoomNonce& roomNonce) {
	XNADDR x{};
	x.ina = MemberInAddr(seat, gen);
	x.inaOnline = x.ina;
	x.wPortOnline = htons(kXnAddrPortOnline);
	const BYTE enet[6] = {'E', 'M', 0, 0, gen, seat};
	std::memcpy(x.abEnet, enet, sizeof enet);
	std::memcpy(x.abOnline, roomNonce.data(), roomNonce.size());
	const BYTE tail[6] = {seat, gen, 'S', 'F', 'X', 'T'};
	std::memcpy(x.abOnline + roomNonce.size(), tail, sizeof tail);   // the last 6 bytes stay zero
	return x;
}

namespace {
constexpr BYTE kIdentityTag[4] = {'S', 'F', 'X', 'I'};
}

XNADDR IdentityXnAddr(uint64_t xuid) {
	XNADDR x{};
	if (!xuid) return x;
	x.ina.S_un.S_addr = htonl(0x0000FFFFu);
	x.inaOnline = x.ina;
	x.abEnet[0] = 'E';
	x.abEnet[1] = 'I';
	std::memcpy(x.abOnline, kIdentityTag, sizeof kIdentityTag);
	for (int i = 0; i < 8; ++i) x.abOnline[sizeof kIdentityTag + i] = static_cast<BYTE>(xuid >> (8 * i));
	return x;
}

std::optional<uint64_t> DecodeIdentityXnAddr(const XNADDR& xnaddr) {
	uint64_t xuid = 0;
	for (int i = 0; i < 8; ++i) xuid |= static_cast<uint64_t>(xnaddr.abOnline[sizeof kIdentityTag + i]) << (8 * i);
	if (!xuid || !(IdentityXnAddr(xuid) == xnaddr)) return std::nullopt;
	return xuid;
}

XNADDR PublishedXnAddr(uint64_t xuid, const XNADDR& bridgeXnAddr) {
	return xuid ? IdentityXnAddr(xuid) : bridgeXnAddr;
}

void Members::OnSeat(const link::Seat& seat, uint64_t selfXuid) {
	std::lock_guard<std::mutex> hold(lock_);
	self_ = SeatGen{seat.seat, seat.gen};
	roomNonce_ = seat.roomNonce;
	history_.clear();
	// The bridge sends our own MEMBER too; until it does, self is known from SEAT alone.
	MemberRecord self;
	self.seat = seat.seat;
	self.gen = seat.gen;
	self.up = true;
	self.ina = seat.ina;
	self.xuid = selfXuid;
	self.xnaddr = PublishedXnAddr(selfXuid, seat.xnaddr);
	history_.push_back(self);
}

void Members::OnMember(const link::Member& member) {
	std::lock_guard<std::mutex> hold(lock_);
	if (member.up) {
		// A seat holds one generation at a time: the previous one has left, whether or not its down was seen.
		for (MemberRecord& old : history_) {
			if (old.seat == member.seat && old.gen != member.gen) old.up = false;
		}
	}
	MemberRecord* record = Find(member.ina);
	if (!record) {
		history_.emplace_back();
		record = &history_.back();
	}
	record->seat = member.seat;
	record->gen = member.gen;
	record->up = member.up;
	record->ina = member.ina;
	record->xnaddr = PublishedXnAddr(member.xuid, member.xnaddr);
	record->xuid = member.xuid;
	record->rttMs = member.rttMs;
	record->name = member.name;
}

void Members::OnLinkDown() {
	std::lock_guard<std::mutex> hold(lock_);
	self_.reset();
	for (MemberRecord& m : history_) m.up = false;
}

std::optional<std::string> Members::NameOf(uint64_t xuid) const {
	std::lock_guard<std::mutex> hold(lock_);
	for (auto it = history_.rbegin(); xuid && it != history_.rend(); ++it) {
		if (it->xuid == xuid && !it->name.empty()) return it->name;
	}
	return std::nullopt;
}

std::optional<MemberRecord> Members::Self() const {
	std::lock_guard<std::mutex> hold(lock_);
	if (!self_) return std::nullopt;
	for (const MemberRecord& m : history_) {
		if (m.seat == self_->seat && m.gen == self_->gen) return m;
	}
	return std::nullopt;
}

link::RoomNonce Members::RoomNonce() const {
	std::lock_guard<std::mutex> hold(lock_);
	return roomNonce_;
}

std::optional<MemberRecord> Members::BySeat(uint8_t seat) const {
	std::lock_guard<std::mutex> hold(lock_);
	for (const MemberRecord& m : history_) {
		if (m.up && m.seat == seat) return m;
	}
	return std::nullopt;
}

std::optional<MemberRecord> Members::ByInAddr(IN_ADDR ina) const {
	std::lock_guard<std::mutex> hold(lock_);
	const MemberRecord* m = Find(ina);
	if (!m) return std::nullopt;
	return *m;
}

std::optional<MemberRecord> Members::ByXnAddr(const XNADDR& xnaddr) const {
	std::lock_guard<std::mutex> hold(lock_);
	// BETA4: one XNADDR per machine, so a rejoin (a new generation, a new IN_ADDR) keeps it: the record up wins, else the
	// latest one that left.
	const MemberRecord* found = nullptr;
	for (const MemberRecord& m : history_) {
		if (!(m.xnaddr == xnaddr)) continue;
		if (m.up) return m;
		found = &m;
	}
	if (!found) return std::nullopt;
	return *found;
}

MemberState Members::StateOf(IN_ADDR ina) const {
	std::lock_guard<std::mutex> hold(lock_);
	const MemberRecord* m = Find(ina);
	if (!m) return MemberState::Unknown;
	return m->up ? MemberState::Up : MemberState::Left;
}

std::vector<MemberRecord> Members::Up() const {
	std::lock_guard<std::mutex> hold(lock_);
	std::vector<MemberRecord> up;
	for (const MemberRecord& m : history_) {
		if (m.up) up.push_back(m);
	}
	std::sort(up.begin(), up.end(), [](const MemberRecord& a, const MemberRecord& b) { return a.seat < b.seat; });
	return up;
}

MemberRecord* Members::Find(IN_ADDR ina) {
	for (MemberRecord& m : history_) {
		if (SameAddr(m.ina, ina)) return &m;
	}
	return nullptr;
}

const MemberRecord* Members::Find(IN_ADDR ina) const {
	for (const MemberRecord& m : history_) {
		if (SameAddr(m.ina, ina)) return &m;
	}
	return nullptr;
}

} // namespace xlive
