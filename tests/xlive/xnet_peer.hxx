// One xlive with its socket module on the fake hub, for the XNet and XSockets tests (XC2). Calls go through the real
// ordinals (xlive::api) under this member's Context::Scope, so several members share one process and one thread the
// way the game's threads share one Context.
#pragma once

#include "Api.hxx"
#include "Context.hxx"
#include "Sockets.hxx"
#include "fake_transport.hxx"
#include "test_support.hxx"

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace xlive::test {

struct XNetPeer {
	XNetPeer(fake::FakeHub& hub, uint64_t xuid, const std::string& name) : bridge(hub) {
		context.id.xuid = xuid;
		context.id.name = name;
		context.log.SetSink([this](const std::string& line) {
			std::lock_guard<std::mutex> hold(linesLock);
			lines.push_back(line);
		});
		sockets = CreateSocketModule(context);
	}
	~XNetPeer() {
		context.Stop();
		DestroySocketModule(sockets);
	}

	void Start() { context.Start(bridge); }

	// Runs f with this member's context current, as the game's threads run with the process context.
	template <typename F>
	auto As(F f) {
		Context::Scope scope(context);
		return f();
	}

	IN_ADDR Ina() const { return context.members.Self()->ina; }
	XNADDR XnAddr() const { return context.members.Self()->xnaddr; }

	// A socket of the given protocol, non-blocking (as every game policy sets it), bound to port.
	SOCKET Open(int type, int protocol, uint16_t port) {
		return As([&] {
			SOCKET s = api::XSocketCreate(AF_INET, type, protocol);
			CHECK(s != INVALID_SOCKET);
			ULONG on = 1;
			CHECK_EQ(api::XSocketIOCTLSocket(s, FIONBIO, &on), 0);
			sockaddr_in local{};
			local.sin_family = AF_INET;
			local.sin_port = htons(port);
			CHECK_EQ(api::XSocketBind(s, reinterpret_cast<const sockaddr*>(&local), sizeof local), 0);
			return s;
		});
	}
	SOCKET OpenVdp(uint16_t port) { return Open(SOCK_DGRAM, kIpprotoVdp, port); }
	SOCKET Listen(uint16_t port) {
		SOCKET s = Open(SOCK_STREAM, IPPROTO_TCP, port);
		As([&] { CHECK_EQ(api::XSocketListen(s, 16), 0); });
		return s;
	}

	// The thread's last error after a call that failed.
	int LastError() { return As([] { return api::XSocketWSAGetLastError(); }); }

	bool HasLine(const std::string& line) {
		std::lock_guard<std::mutex> hold(linesLock);
		for (const std::string& l : lines) {
			if (l.find(line) != std::string::npos) return true;
		}
		return false;
	}
	size_t CountLines(const std::string& line) {
		std::lock_guard<std::mutex> hold(linesLock);
		size_t n = 0;
		for (const std::string& l : lines) n += l.find(line) != std::string::npos ? 1 : 0;
		return n;
	}

	fake::FakeTransport bridge;
	Context context;
	SocketModule* sockets = nullptr;
	std::mutex linesLock;
	std::vector<std::string> lines;
};

inline sockaddr_in To(IN_ADDR ina, uint16_t port) {
	sockaddr_in to{};
	to.sin_family = AF_INET;
	to.sin_port = htons(port);
	to.sin_addr = ina;
	return to;
}

} // namespace xlive::test
