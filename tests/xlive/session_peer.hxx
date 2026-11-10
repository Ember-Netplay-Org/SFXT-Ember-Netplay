// One xlive with XC1's session module on the fake hub, for the XC1 tests: its own Context (so several members run in
// one process), its log lines kept for checks, and On() to make API calls as that member.
#pragma once

#include "Api.hxx"
#include "Context.hxx"
#include "Session.hxx"
#include "fake_transport.hxx"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

namespace xlive::test {

struct Peer {
	Peer(fake::FakeHub& hub, uint64_t xuid, const char* name) : bridge(hub) {
		context.id.xuid = xuid;
		context.id.name = name;
		context.log.SetSink([this](const std::string& line) { lines.push_back(line); });
		CreateSessionModule(context);
	}
	~Peer() { DestroySessionModule(context.sessions); }
	Peer(const Peer&) = delete;
	Peer& operator=(const Peer&) = delete;

	void Start() { context.Start(bridge); }
	SessionModule& sessions() { return *context.sessions; }
	MemberRecord Self() const { return *context.members.Self(); }

	// Runs f with this member's Context as the thread's.
	template <typename F>
	auto On(F f) {
		Context::Scope scope(context);
		return f();
	}

	size_t CountLines(const std::string& text) const {
		return static_cast<size_t>(std::count_if(lines.begin(), lines.end(),
			[&](const std::string& line) { return line.find(text) != std::string::npos; }));
	}
	bool HasLine(const std::string& text) const { return CountLines(text) > 0; }

	fake::FakeTransport bridge;
	Context context;
	std::vector<std::string> lines;
};

inline bool SameRecord(const link::SessionRecord& a, const link::SessionRecord& b) {
	auto sameContexts = std::equal(a.contexts.begin(), a.contexts.end(), b.contexts.begin(), b.contexts.end(),
		[](const link::SessionContext& x, const link::SessionContext& y) { return x.id == y.id && x.value == y.value; });
	auto sameProperties = std::equal(a.properties.begin(), a.properties.end(), b.properties.begin(), b.properties.end(),
		[](const link::SessionProperty& x, const link::SessionProperty& y) {
			return x.id == y.id && x.type == y.type && x.value == y.value;
		});
	return a.xnkid == b.xnkid && std::memcmp(&a.xnkey, &b.xnkey, sizeof a.xnkey) == 0 && a.flags == b.flags &&
		a.maxPublic == b.maxPublic && a.maxPrivate == b.maxPrivate && a.filledPublic == b.filledPublic &&
		a.filledPrivate == b.filledPrivate && a.startCount == b.startCount && a.qosEnabled == b.qosEnabled &&
		a.qos == b.qos && sameContexts && sameProperties;
}

// The record a member's cache holds for (hostSeat, xnkid), if any.
inline std::optional<link::SessionRecord> RoomRecord(Peer& viewer, uint8_t hostSeat, const XNKID& xnkid) {
	for (const RemoteSession& r : viewer.sessions().RoomSessions()) {
		if (r.hostSeat == hostSeat && r.record.xnkid == xnkid) return r.record;
	}
	return std::nullopt;
}

// The host's contexts and property as the game sets them before XSessionCreate (XLIVE_API §4): ranked flag, mode and
// the build's version number.
constexpr DWORD kVersion = 444020209;
inline void SetHostContexts(DWORD gameType = 0, DWORD gameMode = 1) {
	api::XUserSetContext(0, kContextGameType, gameType);
	api::XUserSetContext(0, kContextGameMode, gameMode);
	api::XUserSetContext(0, 2, 99);   // one the search ignores
	DWORD version = kVersion;
	api::XUserSetProperty(0, kPropertyVersion, sizeof version, &version);
}

} // namespace xlive::test
