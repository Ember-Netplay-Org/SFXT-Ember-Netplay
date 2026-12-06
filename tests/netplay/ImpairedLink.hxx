#pragma once

// A bad link between two GGPO sessions in one process: both send to one
// loopback relay port, which passes each datagram on to the other side after
// a one-way delay plus jitter, drops every Nth, or drops everything once cut.
// The library's in-process proxy (src/tests/ggpo_delay_rollback_test.cxx) in
// a reusable shape. Single-threaded: Pump moves what has arrived and sends
// what is due; call it between the sessions' steps.
//
// Deterministic but for the clock: the jitter and the drops are functions of
// each direction's datagram count, not of a random source. Jitter can reorder
// datagrams, as a real link does. Nothing is delayed or dropped until Arm,
// so GGPO's handshake (whose retries take 0.5 s or more) is not part of the
// impairment under test.

#include <winsock2.h>

#include "test_support.hxx"

#include <chrono>
#include <cstdint>
#include <vector>

namespace sfxt::netplay::testbed {

class ImpairedLink {
public:
	using Clock = std::chrono::steady_clock;
	struct Shape {
		int oneWayMs = 0;
		int jitterMs = 0;  // up to this much more, per datagram
		int dropEvery = 0; // every Nth datagram of a direction lost; 0: none
	};

	explicit ImpairedLink(const Shape& shape) : shape_(shape)
	{
		socket_ = Bound(&port_);
		u_long nonBlocking = 1;
		CHECK(ioctlsocket(socket_, FIONBIO, &nonBlocking) == 0);
		// The sessions' own ports: free a moment ago, as their GGPO sockets bind them.
		for (std::uint16_t& peer : peers_) closesocket(Bound(&peer));
		CHECK(peers_[0] != peers_[1]);
	}
	~ImpairedLink() { closesocket(socket_); }
	ImpairedLink(const ImpairedLink&) = delete;
	ImpairedLink& operator=(const ImpairedLink&) = delete;

	// The port session `side` binds, and the one both send to.
	std::uint16_t PeerPort(int side) const { return peers_[side]; }
	std::uint16_t RelayPort() const { return port_; }
	// A loopback port free a moment ago, for a session beside the pair (a watcher's).
	static std::uint16_t FreePort()
	{
		std::uint16_t port = 0;
		closesocket(Bound(&port));
		return port;
	}

	void Arm() { armed_ = true; }
	// From now on nothing gets through, either way: the other machine is gone.
	void Cut() { cut_ = true; }
	std::uint64_t Passed() const { return passed_; }
	std::uint64_t Dropped() const { return dropped_; }

	void Pump()
	{
		for (;;) {
			char bytes[4096];
			sockaddr_in source{};
			int size = sizeof(source);
			const int length = recvfrom(socket_, bytes, sizeof(bytes), 0, reinterpret_cast<sockaddr*>(&source), &size);
			if (length == SOCKET_ERROR) {
				// A send to a port nobody listens on any more comes back as a
				// reset on the next receive: not the end of what is queued.
				if (WSAGetLastError() == WSAECONNRESET) continue;
				break;
			}
			const int side = ntohs(source.sin_port) == peers_[0] ? 0 : 1;
			CHECK(ntohs(source.sin_port) == peers_[side]);
			const std::uint32_t number = ++sequence_[side];
			if (cut_ || (armed_ && shape_.dropEvery && (number + side * 7) % static_cast<std::uint32_t>(shape_.dropEvery) == 0)) {
				++dropped_;
				continue;
			}
			const std::uint32_t jitter =
				armed_ && shape_.jitterMs ? (number * 2654435761u + side * 101u) % static_cast<std::uint32_t>(shape_.jitterMs + 1) : 0;
			const int delayMs = armed_ ? shape_.oneWayMs + static_cast<int>(jitter) : 0;
			pending_.push_back({Clock::now() + std::chrono::milliseconds(delayMs), peers_[1 - side],
				std::vector<char>(bytes, bytes + length)});
		}
		const Clock::time_point now = Clock::now();
		for (auto it = pending_.begin(); it != pending_.end();) {
			if (it->due > now) {
				++it;
				continue;
			}
			if (!cut_) Send(it->to, it->bytes);
			it = pending_.erase(it);
		}
	}

private:
	struct Datagram {
		Clock::time_point due;
		std::uint16_t to;
		std::vector<char> bytes;
	};

	static SOCKET Bound(std::uint16_t* port)
	{
		const SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
		CHECK(s != INVALID_SOCKET);
		sockaddr_in address{};
		address.sin_family = AF_INET;
		address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		CHECK(bind(s, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0);
		int size = sizeof(address);
		CHECK(getsockname(s, reinterpret_cast<sockaddr*>(&address), &size) == 0);
		*port = ntohs(address.sin_port);
		return s;
	}

	void Send(std::uint16_t port, const std::vector<char>& bytes)
	{
		sockaddr_in to{};
		to.sin_family = AF_INET;
		to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		to.sin_port = htons(port);
		sendto(socket_, bytes.data(), static_cast<int>(bytes.size()), 0, reinterpret_cast<const sockaddr*>(&to), sizeof(to));
		++passed_;
	}

	Shape shape_;
	SOCKET socket_ = INVALID_SOCKET;
	std::uint16_t port_ = 0;
	std::uint16_t peers_[2] = {};
	std::uint32_t sequence_[2] = {};
	bool armed_ = false, cut_ = false;
	std::uint64_t passed_ = 0, dropped_ = 0;
	std::vector<Datagram> pending_;
};

} // namespace sfxt::netplay::testbed
