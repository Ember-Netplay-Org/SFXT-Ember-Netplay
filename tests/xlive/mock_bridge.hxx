// An I2 server on real loopback sockets, written from the spec (BUILD_PLAN §2 I2), for LinkTransport's tests: it
// accepts xlives on TCP 127.0.0.1:L, decodes what they send through the codec, and answers on UDP 127.0.0.1:L. It has
// no room logic of its own (FakeHub has that): a test reads the frames a client sent and scripts every answer, and
// can stall the reads, drop every connection (the bridge exited) and listen again on the same port.
//
// One thread polls the sockets; a test calls the rest from its own thread. Every getter returns a copy taken under
// the lock, and the Wait* calls block on a condition variable with a timeout, so a broken transport fails a check
// instead of hanging the test.
#pragma once

#include "LinkProtocol.hxx"

#include <ws2tcpip.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace xlive::mock {

struct ReceivedDatagram {
	link::Datagram datagram;
	uint16_t fromPort = 0;   // the sender's UDP port on 127.0.0.1
};

class MockBridge {
public:
	// Listens on 127.0.0.1:port for TCP and UDP; port 0 picks one that is free for both. Exits the test (code 1) when no
	// port binds both.
	explicit MockBridge(uint16_t port = 0) {
		WSADATA wsa;
		WSAStartup(MAKEWORD(2, 2), &wsa);
		port_ = port;
		Up();
	}

	~MockBridge() {
		Down();
		WSACleanup();
	}

	MockBridge(const MockBridge&) = delete;
	MockBridge& operator=(const MockBridge&) = delete;

	uint16_t port() const { return port_; }

	// The bridge exits: every connection is reset (no TIME_WAIT, so Up can bind the same port at once) and the port
	// stops answering.
	void Down() {
		running_ = false;
		if (thread_.joinable()) thread_.join();
		std::lock_guard<std::mutex> hold(lock_);
		for (auto& client : clients_) Abort(*client);
		CloseSocket(listener_);
		CloseSocket(udp_);
		cv_.notify_all();
	}

	// The bridge comes back on the same port.
	void Up() {
		bool bound = false;
		for (int attempt = 0; attempt < kBindTries && !bound; ++attempt) {
			bound = Bind(attempt);
			if (!bound && port_) std::this_thread::sleep_for(std::chrono::milliseconds(20));   // a fixed port: wait for it
		}
		if (!bound) {
			// Going on with port 0 would only show up later as a transport that never connects.
			std::fprintf(stderr, "mock bridge: no loopback port binds both TCP and UDP (port %u, error %d)\n",
				static_cast<unsigned>(port_), WSAGetLastError());
			std::exit(1);
		}
		running_ = true;
		thread_ = std::thread([this] { Run(); });
	}

	// A loopback port free for both TCP and UDP a moment ago, released again (for a real bridge to bind).
	static uint16_t FreePort() {
		for (int attempt = 0; attempt < kBindTries; ++attempt) {
			SOCKET tcp = INVALID_SOCKET;
			SOCKET udp = INVALID_SOCKET;
			uint16_t port = BindPair(0, attempt, tcp, udp);
			if (!port) continue;
			closesocket(tcp);
			closesocket(udp);
			return port;
		}
		return 0;
	}

	void Restart() {
		Down();
		Up();
	}

	// Stops reading every client's TCP (the bridge is wedged); the xlive side's sends then fill the socket buffers.
	void Stall(bool stalled) { stalled_ = stalled; }
	// The receive buffer of connections accepted from now on; small makes a stall bite sooner.
	void SetReceiveBuffer(int bytes) { receiveBuffer_ = bytes; }
	void SetRegisterEcho(bool echo) { echo_ = echo; }

	size_t clients() const {
		std::lock_guard<std::mutex> hold(lock_);
		return clients_.size();
	}

	std::vector<link::Frame> Frames(size_t client) const {
		std::lock_guard<std::mutex> hold(lock_);
		return client < clients_.size() ? clients_[client]->frames : std::vector<link::Frame>{};
	}

	// Every TCP_DATA byte a client sent on one connection, in order.
	std::vector<uint8_t> TcpBytes(size_t client, uint32_t conn) const {
		std::lock_guard<std::mutex> hold(lock_);
		if (client >= clients_.size()) return {};
		auto it = clients_[client]->tcp.find(conn);
		return it == clients_[client]->tcp.end() ? std::vector<uint8_t>{} : it->second;
	}

	size_t TcpByteCount(size_t client, uint32_t conn) const {
		std::lock_guard<std::mutex> hold(lock_);
		if (client >= clients_.size()) return 0;
		auto it = clients_[client]->tcp.find(conn);
		return it == clients_[client]->tcp.end() ? 0 : it->second.size();
	}

	bool Closed(size_t client) const {
		std::lock_guard<std::mutex> hold(lock_);
		return client < clients_.size() && clients_[client]->closed;
	}

	std::vector<ReceivedDatagram> Datagrams() const {
		std::lock_guard<std::mutex> hold(lock_);
		return datagrams_;
	}


	bool WaitClients(size_t n, uint32_t timeoutMs) const {
		return WaitUntil([&] { return clients_.size() >= n; }, timeoutMs);
	}

	bool WaitFrames(size_t client, size_t n, uint32_t timeoutMs) const {
		return WaitUntil([&] {
			return client < clients_.size() && clients_[client]->frames.size() >= n;
		}, timeoutMs);
	}

	bool WaitTcpBytes(size_t client, uint32_t conn, size_t n, uint32_t timeoutMs) const {
		return WaitUntil([&] {
			if (client >= clients_.size()) return false;
			auto it = clients_[client]->tcp.find(conn);
			return it != clients_[client]->tcp.end() && it->second.size() >= n;
		}, timeoutMs);
	}

	bool WaitClosed(size_t client, uint32_t timeoutMs) const {
		return WaitUntil([&] {
			return client < clients_.size() && clients_[client]->closed;
		}, timeoutMs);
	}

	bool WaitDatagrams(size_t n, uint32_t timeoutMs) const {
		return WaitUntil([&] { return datagrams_.size() >= n; }, timeoutMs);
	}

	// Sends one b→x frame (blocking, from the test's thread). False if it does not encode or the client is gone.
	bool Send(size_t client, const link::Frame& frame) {
		std::vector<uint8_t> bytes;
		if (!link::Encode(frame, link::Direction::ToXlive, bytes)) return false;
		return SendRaw(client, bytes);
	}

	bool SendRaw(size_t client, const std::vector<uint8_t>& bytes) {
		SOCKET s = SocketOf(client);
		if (s == INVALID_SOCKET) return false;
		for (size_t at = 0; at < bytes.size();) {
			int n = send(s, reinterpret_cast<const char*>(bytes.data() + at), static_cast<int>(bytes.size() - at), 0);
			if (n <= 0) return false;
			at += static_cast<size_t>(n);
		}
		return true;
	}

	// Closes one connection the polite way (FIN), as the bridge does after a DENY.
	void Close(size_t client) {
		SOCKET s = SocketOf(client);
		if (s != INVALID_SOCKET) shutdown(s, SD_SEND);
	}

	// A b→x datagram to a client's UDP port, from the bridge's own port (the only source xlive accepts).
	void SendDatagram(uint16_t toPort, const link::Datagram& datagram) {
		std::vector<uint8_t> bytes;
		link::EncodeDatagram(datagram, bytes);
		sockaddr_in to = Loopback(toPort);
		std::lock_guard<std::mutex> hold(lock_);
		sendto(udp_, reinterpret_cast<const char*>(bytes.data()), static_cast<int>(bytes.size()), 0,
			reinterpret_cast<const sockaddr*>(&to), sizeof to);
	}

	static sockaddr_in Loopback(uint16_t port) {
		sockaddr_in a{};
		a.sin_family = AF_INET;
		a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		a.sin_port = htons(port);
		return a;
	}

private:
	static constexpr int kBindTries = 50;

	// The predicate runs under the lock and reads the members directly.
	template <typename Predicate>
	bool WaitUntil(Predicate predicate, uint32_t timeoutMs) const {
		std::unique_lock<std::mutex> hold(lock_);
		return cv_.wait_for(hold, std::chrono::milliseconds(timeoutMs), predicate);
	}

	struct Client {
		SOCKET socket = INVALID_SOCKET;
		bool closed = false;
		std::vector<uint8_t> inbox;
		std::vector<link::Frame> frames;
		std::map<uint32_t, std::vector<uint8_t>> tcp;
	};

	static void CloseSocket(SOCKET& s) {
		if (s != INVALID_SOCKET) closesocket(s);
		s = INVALID_SOCKET;
	}

	static void Abort(Client& client) {
		if (client.socket == INVALID_SOCKET) return;
		linger reset{1, 0};
		setsockopt(client.socket, SOL_SOCKET, SO_LINGER, reinterpret_cast<const char*>(&reset), sizeof reset);
		CloseSocket(client.socket);
		client.closed = true;
	}

	SOCKET SocketOf(size_t client) const {
		std::lock_guard<std::mutex> hold(lock_);
		return client < clients_.size() ? clients_[client]->socket : INVALID_SOCKET;
	}

	// Binds TCP (listening) and UDP on 127.0.0.1:port and returns the port, or 0 with nothing bound. Port 0 picks one:
	// the OS hands out an ephemeral port for one protocol and the other must take the same number. Windows reserves
	// port blocks per protocol (`netsh int ipv4 show excludedportrange protocol=udp`, often 100 or more ports inside the
	// ephemeral range, e.g. for Hyper-V), and ephemeral ports are handed out nearly in sequence: while the TCP pick is
	// inside a block reserved for UDP only, every TCP-first attempt fails its UDP bind (and the other way round), however
	// often it is retried. So the attempts alternate which protocol picks the port.
	static uint16_t BindPair(uint16_t port, int attempt, SOCKET& tcpOut, SOCKET& udpOut, int receiveBuffer = 0) {
		SOCKET tcp = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
		SOCKET udp = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
		BOOL exclusive = TRUE;
		setsockopt(tcp, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&exclusive), sizeof exclusive);
		if (receiveBuffer > 0) {
			setsockopt(tcp, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char*>(&receiveBuffer), sizeof receiveBuffer);
		}
		SOCKET first = attempt % 2 == 0 ? tcp : udp;
		SOCKET second = first == tcp ? udp : tcp;
		sockaddr_in at = Loopback(port);
		int size = sizeof at;
		bool ok = bind(first, reinterpret_cast<const sockaddr*>(&at), sizeof at) == 0 &&
			getsockname(first, reinterpret_cast<sockaddr*>(&at), &size) == 0 &&
			bind(second, reinterpret_cast<const sockaddr*>(&at), sizeof at) == 0 && listen(tcp, 8) == 0;
		if (!ok) {
			int error = WSAGetLastError();
			closesocket(tcp);
			closesocket(udp);
			WSASetLastError(error);
			return 0;
		}
		tcpOut = tcp;
		udpOut = udp;
		return ntohs(at.sin_port);
	}

	bool Bind(int attempt) {
		SOCKET tcp = INVALID_SOCKET;
		SOCKET udp = INVALID_SOCKET;
		uint16_t port = BindPair(port_, attempt, tcp, udp, receiveBuffer_);
		if (!port) return false;
		u_long nonblocking = 1;
		ioctlsocket(udp, FIONBIO, &nonblocking);
		std::lock_guard<std::mutex> hold(lock_);
		port_ = port;
		listener_ = tcp;
		udp_ = udp;
		return true;
	}

	void Run() {
		std::vector<uint8_t> buffer(64 * 1024);
		while (running_) {
			fd_set read;
			FD_ZERO(&read);
			std::vector<Client*> polled;
			{
				std::lock_guard<std::mutex> hold(lock_);
				if (listener_ != INVALID_SOCKET) FD_SET(listener_, &read);
				if (udp_ != INVALID_SOCKET) FD_SET(udp_, &read);
				if (!stalled_) {
					for (auto& client : clients_) {
						if (client->closed || read.fd_count >= FD_SETSIZE) continue;
						FD_SET(client->socket, &read);
						polled.push_back(client.get());
					}
				}
			}
			timeval tick{0, 5000};
			if (select(0, &read, nullptr, nullptr, &tick) <= 0) continue;

			std::lock_guard<std::mutex> hold(lock_);
			if (FD_ISSET(listener_, &read)) {
				SOCKET s = accept(listener_, nullptr, nullptr);
				if (s != INVALID_SOCKET) {
					auto client = std::make_unique<Client>();
					client->socket = s;
					clients_.push_back(std::move(client));
				}
			}
			if (FD_ISSET(udp_, &read)) ReadDatagrams(buffer);
			for (Client* client : polled) {
				if (FD_ISSET(client->socket, &read)) ReadClient(*client, buffer);
			}
			cv_.notify_all();
		}
	}

	void ReadClient(Client& client, std::vector<uint8_t>& buffer) {
		int n = recv(client.socket, reinterpret_cast<char*>(buffer.data()), static_cast<int>(buffer.size()), 0);
		if (n <= 0) {
			CloseSocket(client.socket);
			client.closed = true;
			return;
		}
		client.inbox.insert(client.inbox.end(), buffer.begin(), buffer.begin() + n);
		size_t used = 0;
		for (;;) {
			link::Frame frame;
			size_t consumed = 0;
			link::DecodeStatus status = link::Decode(client.inbox.data() + used, client.inbox.size() - used,
				link::Direction::ToBridge, frame, consumed);
			if (status != link::DecodeStatus::Ok) break;   // NeedMore; a bad frame stays and shows up as no frame
			used += consumed;
			if (const auto* data = std::get_if<link::TcpData>(&frame)) {
				auto& bytes = client.tcp[data->conn];
				bytes.insert(bytes.end(), data->bytes.begin(), data->bytes.end());
				// The bytes are kept by connection; the frame itself is kept without them, so megabyte tests stay
				// small.
				client.frames.push_back(link::Frame{link::TcpData{data->conn, {}}});
				continue;
			}
			client.frames.push_back(std::move(frame));
		}
		client.inbox.erase(client.inbox.begin(), client.inbox.begin() + static_cast<std::ptrdiff_t>(used));
	}

	void ReadDatagrams(std::vector<uint8_t>& buffer) {
		for (;;) {
			sockaddr_in from{};
			int fromSize = sizeof from;
			int n = recvfrom(udp_, reinterpret_cast<char*>(buffer.data()), static_cast<int>(buffer.size()), 0,
				reinterpret_cast<sockaddr*>(&from), &fromSize);
			if (n < 0) return;
			ReceivedDatagram received;
			received.fromPort = ntohs(from.sin_port);
			if (!link::DecodeDatagram(buffer.data(), static_cast<size_t>(n), received.datagram)) continue;
			if (received.datagram.kind == link::DatagramKind::Register && echo_) {
				sendto(udp_, reinterpret_cast<const char*>(buffer.data()), n, 0, reinterpret_cast<const sockaddr*>(&from),
					fromSize);
			}
			datagrams_.push_back(std::move(received));
		}
	}

	mutable std::mutex lock_;
	mutable std::condition_variable cv_;
	std::thread thread_;
	std::atomic<bool> running_{false};
	std::atomic<bool> stalled_{false};
	std::atomic<bool> echo_{true};
	std::atomic<int> receiveBuffer_{0};
	uint16_t port_ = 0;
	SOCKET listener_ = INVALID_SOCKET;
	SOCKET udp_ = INVALID_SOCKET;
	std::vector<std::unique_ptr<Client>> clients_;   // by accept order since construction, closed ones included
	std::vector<ReceivedDatagram> datagrams_;
};

} // namespace xlive::mock
