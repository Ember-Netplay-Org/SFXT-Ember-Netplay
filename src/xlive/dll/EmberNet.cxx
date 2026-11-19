// EmberNet (BUILD_PLAN §2 I6): what the sidecar asks Ember's xlive.dll about the room. Every call reads the process
// Context (the sidecar's threads never open a Scope), so before XLiveInitializeEx the room is simply empty.
#include "EmberNet.h"

#include "Context.hxx"
#include "Dll.hxx"
#include "LinkTransport.hxx"
#include "Session.hxx"

#include <algorithm>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <utility>

namespace xlive::dll {
namespace {

// Lines nobody polls (a sidecar without the I8 protocol) stop piling up here; the oldest go first.
constexpr size_t kMaxQueuedLines = 4096;
// A LINE frame is [u8 seat][bytes] inside an I2 frame of at most kMaxFrame bytes.
constexpr size_t kMaxLineBytes = link::kMaxFrame - 2;

class Inbox final : public ITransportListener {
public:
	void OnLine(uint8_t srcSeat, const std::string& utf8) override {
		std::lock_guard<std::mutex> hold(lock_);
		if (lines_.size() == kMaxQueuedLines) {
			lines_.pop_front();
			if (!dropping_) {
				dropping_ = true;
				if (Context* context = Context::Current()) context->log.Printf("EmberNet: lines dropped, nobody polls");
			}
		}
		lines_.emplace_back(srcSeat, utf8);
	}

	// A new seat is a new room view (the link came back): the old seats' lines mean nothing in it.
	void OnSeat(const link::Seat&) override {
		std::lock_guard<std::mutex> hold(lock_);
		lines_.clear();
	}

	bool Take(int& seat, std::string& line) {
		std::lock_guard<std::mutex> hold(lock_);
		if (lines_.empty()) return false;
		seat = lines_.front().first;
		line = std::move(lines_.front().second);
		lines_.pop_front();
		dropping_ = false;
		return true;
	}

private:
	std::mutex lock_;
	std::deque<std::pair<uint8_t, std::string>> lines_;
	bool dropping_ = false;
};

Inbox g_inbox;

void Fill(EmberNetMember& out, const MemberRecord& member) {
	out = EmberNetMember{};
	out.seat = member.seat;
	out.gen = member.gen;
	out.up = member.up ? 1 : 0;
	out.rttMs = member.rttMs;
	std::memcpy(&out.ina, &member.ina, sizeof out.ina);
	out.xuid = member.xuid;
	const size_t n = std::min(member.name.size(), sizeof out.name - 1);
	std::memcpy(out.name, member.name.data(), n);
}

} // namespace

ITransportListener& LineInbox() { return g_inbox; }

} // namespace xlive::dll

using xlive::Context;
using xlive::MemberRecord;

extern "C" int __cdecl EmberNet_Version(void) { return EMBERNET_VERSION; }

extern "C" int __cdecl EmberNet_Self(EmberNetMember* out) {
	Context* context = Context::Current();
	if (!out || !context) return 0;
	const std::optional<MemberRecord> self = context->members.Self();
	if (!self) return 0;
	xlive::dll::Fill(*out, *self);
	return 1;
}

// The members up, by seat, as many as fit: the count written.
extern "C" int __cdecl EmberNet_Members(EmberNetMember* out, int max) {
	Context* context = Context::Current();
	if (!out || max <= 0 || !context) return 0;
	const std::vector<MemberRecord> up = context->members.Up();
	const int n = std::min(max, static_cast<int>(up.size()));
	for (int i = 0; i < n; ++i) xlive::dll::Fill(out[i], up[i]);
	return n;
}

// 0 once the line is queued for the room; -1 without a seat (no room yet), for a seat that is not 0..5, or a line too
// long for one LINE frame.
extern "C" int __cdecl EmberNet_SendLine(int seat, const char* utf8) {
	Context* context = Context::Current();
	if (!utf8 || !context || !context->transport || !context->members.Self()) return -1;
	if (seat != -1 && (seat < 0 || seat >= xlive::kMaxMembers)) return -1;
	const size_t size = std::strlen(utf8);
	if (size > xlive::dll::kMaxLineBytes) return -1;
	const uint8_t dst = seat == -1 ? xlive::link::kAllOthers : static_cast<uint8_t>(seat);
	context->transport->SendLine(dst, std::string(utf8, size));
	return 0;
}

// The oldest line not yet polled, cut to cap - 1 bytes and NUL-terminated.
extern "C" int __cdecl EmberNet_PollLine(int* fromSeat, char* buf, int cap) {
	if (!fromSeat || !buf || cap <= 0) return 0;
	int seat = 0;
	std::string line;
	if (!xlive::dll::g_inbox.Take(seat, line)) return 0;
	const size_t n = std::min(line.size(), static_cast<size_t>(cap) - 1);
	std::memcpy(buf, line.data(), n);
	buf[n] = '\0';
	*fromSeat = seat;
	return 1;
}

// B, the same rule the link and the sidecar use, before XLiveInitializeEx too.
extern "C" int __cdecl EmberNet_PortBase(void) {
	Context* context = Context::Current();
	return context ? context->settings.portBase : xlive::PortBaseFromEnvironment();
}

extern "C" int __cdecl EmberNet_SessionStarts(void) {
	Context* context = Context::Current();
	if (!context || !context->sessions) return 0;
	const HANDLE session = context->sessions->LastCreated();
	if (!session) return 0;
	const std::optional<xlive::LocalSession> s = context->sessions->SessionOf(session);
	return s && !s->deleted ? static_cast<int>(s->startCount) : 0;
}

// NAME: Settings' player name (Dll.hxx RenameSelf).
extern "C" int __cdecl EmberNet_SetName(const char* name) { return xlive::dll::RenameSelf(name); }

// HOOKS: the room host's invite (Session.hxx AcceptRoomInvite, XLIVE_API §9.1).
extern "C" int __cdecl EmberNet_AcceptRoomInvite(void) {
	Context* context = Context::Current();
	if (!context || !context->sessions) return -1;
	switch (context->sessions->AcceptRoomInvite()) {
	case xlive::SessionModule::InviteResult::Posted: return 1;
	case xlive::SessionModule::InviteResult::NoHostSession: return 0;
	default: return -1;
	}
}