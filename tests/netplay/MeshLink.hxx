#pragma once

// A bad link between N GGPO sessions in one process (a 2v2's four machines, docs/design/EMBER_2V2.md section 3.2):
// every machine talks to every other, each ordered pair through a loopback relay socket of its own. Machine i sends to
// RelayPort(i, j) for machine j; a datagram that arrives there is passed on to j out of RelayPort(j, i), the address j
// sends to for i, after a one-way delay plus jitter, or is dropped (every Nth of a direction, or everything to and from
// a machine once it is cut off). GGPO matches a peer by the address it sends to, so each session sees each other one at
// one address, as through the room's links. ImpairedLink's rules otherwise: deterministic but for the clock, nothing
// delayed or dropped until Arm, single-threaded (Pump between the sessions' steps).

#include <winsock2.h>

#include "test_support.hxx"

#include <array>
#include <chrono>
#include <cstdint>
#include <vector>

namespace sfxt::netplay::testbed {

template <int N>
class MeshLink {
public:
	using Clock = std::chrono::steady_clock;
	struct Shape {
		int oneWayMs = 0;
		int jitterMs = 0;
		int dropEvery = 0;
		int distantSeat = -1; // when set, only this seat has long links
	};

	explicit MeshLink(const Shape& shape) : shape_(shape)
	{
		for (int i = 0; i < N; ++i) {
			for (int j = 0; j < N; ++j) {
				if (i == j) continue;
				relays_[i][j] = Bound(&relayPorts_[i][j]);
				u_long nonBlocking = 1;
				CHECK(ioctlsocket(relays_[i][j], FIONBIO, &nonBlocking) == 0);
			}
		}
		for (std::uint16_t& peer : peers_) closesocket(Bound(&peer)); // free a moment ago, as the sessions bind them
	}
	~MeshLink()
	{
		for (int i = 0; i < N; ++i)
			for (int j = 0; j < N; ++j)
				if (i != j) closesocket(relays_[i][j]);
	}
	MeshLink(const MeshLink&) = delete;
	MeshLink& operator=(const MeshLink&) = delete;

	// The port machine `i` binds, and the one it sends to for machine `j`.
	std::uint16_t PeerPort(int i) const { return peers_[i]; }
	std::uint16_t RelayPort(int i, int j) const { return relayPorts_[i][j]; }

	void Arm() { armed_ = true; }
	// From now on nothing reaches machine `i` or leaves it: it is gone.
	void CutOff(int i) { cutOff_[i] = true; }
	// Machine `i`'s datagrams pass again.
	void Restore(int i) { cutOff_[i] = false; }
	std::uint64_t Passed() const { return passed_; }
	std::uint64_t Dropped() const { return dropped_; }

	void Pump()
	{
		for (int i = 0; i < N; ++i) {
			for (int j = 0; j < N; ++j) {
				if (i != j) Receive(i, j);
			}
		}
		const Clock::time_point now = Clock::now();
		for (auto it = pending_.begin(); it != pending_.end();) {
			if (it->due > now) {
				++it;
				continue;
			}
			if (!cutOff_[it->from] && !cutOff_[it->to]) Send(it->from, it->to, it->bytes);
			it = pending_.erase(it);
		}
	}

private:
	struct Datagram {
		Clock::time_point due;
		int from, to;
		std::vector<char> bytes;
	};

	// What machine i sent for machine j.
	void Receive(int i, int j)
	{
		for (;;) {
			char bytes[4096];
			sockaddr_in source{};
			int size = sizeof(source);
			const int length = recvfrom(relays_[i][j], bytes, sizeof(bytes), 0, reinterpret_cast<sockaddr*>(&source), &size);
			if (length == SOCKET_ERROR) {
				if (WSAGetLastError() == WSAECONNRESET) continue; // a send to a closed port, reported late
				return;
			}
			CHECK(ntohs(source.sin_port) == peers_[i]);
			const std::uint32_t number = ++sequence_[i][j];
			const bool drop = armed_ && shape_.dropEvery &&
				(number + static_cast<std::uint32_t>(i * 7 + j * 3)) % static_cast<std::uint32_t>(shape_.dropEvery) == 0;
			if (cutOff_[i] || cutOff_[j] || drop) {
				++dropped_;
				continue;
			}
			const std::uint32_t jitter = armed_ && shape_.jitterMs
				? (number * 2654435761u + static_cast<std::uint32_t>(i * 101 + j * 37)) % static_cast<std::uint32_t>(shape_.jitterMs + 1)
				: 0;
			const bool distant = shape_.distantSeat < 0 || shape_.distantSeat == i || shape_.distantSeat == j;
			const int delayMs = armed_ ? (distant ? shape_.oneWayMs : 6) + static_cast<int>(jitter) : 0;
			pending_.push_back({Clock::now() + std::chrono::milliseconds(delayMs), i, j, std::vector<char>(bytes, bytes + length)});
		}
	}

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

	// Out of the socket machine `to` sends to for `from`, so `to` sees it come from there.
	void Send(int from, int to, const std::vector<char>& bytes)
	{
		sockaddr_in address{};
		address.sin_family = AF_INET;
		address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		address.sin_port = htons(peers_[to]);
		sendto(relays_[to][from], bytes.data(), static_cast<int>(bytes.size()), 0, reinterpret_cast<const sockaddr*>(&address),
			sizeof(address));
		++passed_;
	}

	Shape shape_;
	std::array<std::array<SOCKET, N>, N> relays_{};
	std::array<std::array<std::uint16_t, N>, N> relayPorts_{};
	std::array<std::uint16_t, N> peers_{};
	std::array<std::array<std::uint32_t, N>, N> sequence_{};
	std::array<bool, N> cutOff_{};
	bool armed_ = false;
	std::uint64_t passed_ = 0, dropped_ = 0;
	std::vector<Datagram> pending_;
};

} // namespace sfxt::netplay::testbed
