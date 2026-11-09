// One xlive with XC1's user module on the fake hub, for the XC1 tests: its own Context (so several members run in one
// process), its log lines kept for checks, and On() to make API calls as that member.
#pragma once

#include "Api.hxx"
#include "Context.hxx"
#include "User.hxx"
#include "fake_transport.hxx"

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace xlive::test {

struct Peer {
	Peer(fake::FakeHub& hub, uint64_t xuid, const char* name) : bridge(hub) {
		context.id.xuid = xuid;
		context.id.name = name;
		context.log.SetSink([this](const std::string& line) { lines.push_back(line); });
		CreateUserModule(context);
	}
	~Peer() { DestroyUserModule(context.users); }
	Peer(const Peer&) = delete;
	Peer& operator=(const Peer&) = delete;

	void Start() { context.Start(bridge); }
	UserModule& users() { return *context.users; }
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

} // namespace xlive::test
