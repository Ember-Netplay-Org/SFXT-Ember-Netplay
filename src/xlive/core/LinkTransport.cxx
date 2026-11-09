#include "LinkTransport.hxx"

#include "Log.hxx"

#include <ws2tcpip.h>
#include <mstcpip.h>
#include <timeapi.h>

#include <algorithm>
#include <atomic>
#include <climits>
#include <cstdlib>
#include <iterator>
#include <optional>
#include <utility>


namespace xlive {
namespace {

constexpr size_t kFrameRoom = link::kFrameHeader + link::kMaxFrame;   // the largest encoded frame
// A queue block holds several of the largest frames, so most blocks carry many small ones and the I/O thread
// writes them with one send.
constexpr size_t kBlockBytes = 4 * kFrameRoom;
// Blocks kept for reuse after they are sent: enough for steady traffic; a burst's extra blocks are freed.
constexpr size_t kMaxSpareBlocks = 2;
constexpr size_t kReadChunk = 64 * 1024;
// A loopback connect is answered at once, by the bridge or by a reset. Without the SYN retransmission switch below
// (older Windows, Wine) a refused one takes about 2 s, so give up sooner and keep the 500 ms rhythm close.
constexpr uint32_t kConnectTimeoutMs = 1000;
// How long Stop waits for BYE to leave; the bridge also handles a link that just closes.
constexpr uint32_t kByeFlushMs = 250;

template <typename... Fs>
struct Overloaded : Fs... {
	using Fs::operator()...;
};
template <typename... Fs>
Overloaded(Fs...) -> Overloaded<Fs...>;

bool Due(uint32_t now, uint32_t at) { return static_cast<int32_t>(now - at) >= 0; }
uint32_t Until(uint32_t now, uint32_t at) { return Due(now, at) ? 0 : at - now; }

sockaddr_in Loopback(uint16_t port) {
	sockaddr_in a{};
	a.sin_family = AF_INET;
	a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	a.sin_port = htons(port);
	return a;
}

// A connect to a loopback port nobody listens on fails at once instead of after the default SYN retries (~2 s).
// Best effort: Windows before 10 1703 and Wine reject the ioctl, and kConnectTimeoutMs covers them.
void FailFastOnRefusal(SOCKET s) {
	TCP_INITIAL_RTO_PARAMETERS rto{TCP_INITIAL_RTO_UNSPECIFIED_RTT, TCP_INITIAL_RTO_NO_SYN_RETRANSMISSIONS};
	DWORD bytes = 0;
	WSAIoctl(s, SIO_TCP_INITIAL_RTO, &rto, sizeof rto, nullptr, 0, &bytes, nullptr, nullptr);
}

std::optional<uint16_t> PortFromVariable(const char* name) {
	char value[16];
	DWORD n = GetEnvironmentVariableA(name, value, sizeof value);
	if (n == 0 || n >= sizeof value) return std::nullopt;
	char* end = nullptr;
	unsigned long port = std::strtoul(value, &end, 10);
	if (end == value || *end != '\0' || port == 0 || port > 0xFFFF) return std::nullopt;
	return static_cast<uint16_t>(port);
}

} // namespace

uint16_t PortBaseFromEnvironment(Log* log) {
	char value[16];
	DWORD n = GetEnvironmentVariableA("SFXT_BRIDGE_PORT", value, sizeof value);
	if (n == 0) return kDefaultBridgePort;
	if (n < sizeof value) {
		char* end = nullptr;
		unsigned long base = std::strtoul(value, &end, 10);
		if (end != value && *end == '\0' && UsablePortBase(base)) return static_cast<uint16_t>(base);
	}
	static std::atomic<bool> logged{false};
	if (log && !logged.exchange(true, std::memory_order_acq_rel)) {
		log->Printf("link error: SFXT_BRIDGE_PORT %s is not a usable port base (%u..%u), using %u",
			n < sizeof value ? value : "(too long)", kMinPortBase, kMaxPortBase,
			static_cast<unsigned>(kDefaultBridgePort));
	}
	return kDefaultBridgePort;
}

uint16_t LinkPortFromEnvironment(Log* log) {
	if (auto link = PortFromVariable("SFXT_LINK_PORT")) return *link;
	return PortBaseFromEnvironment(log);
}

// FrameQueue

std::vector<uint8_t>& FrameQueue::Tail() {
	if (blocks_.empty() || blocks_.back().capacity() - blocks_.back().size() < kFrameRoom) {
		std::vector<uint8_t> block;
		if (!spare_.empty()) {
			block = std::move(spare_.back());
			spare_.pop_back();
		}
		block.reserve(kBlockBytes);
		blocks_.push_back(std::move(block));
	}
	return blocks_.back();
}

bool FrameQueue::Take(std::vector<uint8_t>& out) {
	if (blocks_.empty()) return false;
	Recycle(std::move(out));
	out = std::move(blocks_.front());
	blocks_.pop_front();
	bytes_ -= out.size();
	return true;
}

void FrameQueue::Clear() {
	for (std::vector<uint8_t>& block : blocks_) Recycle(std::move(block));
	blocks_.clear();
	bytes_ = 0;
}

void FrameQueue::Recycle(std::vector<uint8_t>&& block) {
	if (block.capacity() < kBlockBytes || spare_.size() >= kMaxSpareBlocks) return;   // freed with the moved-from owner
	block.clear();
	spare_.push_back(std::move(block));
}

// LinkTransport: the callers' side

LinkTransport::LinkTransport(LinkOptions options) : options_(options), bridge_(Loopback(options.linkPort)) {}

LinkTransport::~LinkTransport() { Stop(); }

void LinkTransport::Start(const link::Hello& hello, ITransportListener* listener) {
	if (thread_.joinable()) return;
	WSADATA wsa;
	WSAStartup(MAKEWORD(2, 2), &wsa);
	hello_ = hello;
	listener_ = listener;
	stopping_ = false;
	accepting_ = false;
	overflow_ = false;
	queue_.Clear();

	wake_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
	tcpEvent_ = WSACreateEvent();

	state_ = State::Waiting;
	nextAttemptMs_ = NowMs();
	thread_ = std::thread([this] { Run(); });
}

void LinkTransport::Stop() {
	if (!thread_.joinable()) return;
	{
		std::lock_guard<std::mutex> hold(lock_);
		stopping_ = true;
	}
	SetEvent(wake_);
	thread_.join();

	up_.store(false, std::memory_order_release);
	WSACloseEvent(tcpEvent_);
	CloseHandle(wake_);
	tcpEvent_ = WSA_INVALID_EVENT;
	wake_ = nullptr;
	listener_ = nullptr;
	WSACleanup();
}

uint32_t LinkTransport::NowMs() const { return timeGetTime(); }

void LinkTransport::SendFrame(const link::Frame& frame) {
	bool wake = false;
	bool unfit = false;
	{
		std::lock_guard<std::mutex> hold(lock_);
		if (!accepting_ || overflow_) return;
		if (queue_.bytes() >= options_.maxQueuedBytes) {
			overflow_ = true;
			wake = true;
		} else {
			// The I/O thread sleeps only once it has written everything or the socket is full (then FD_WRITE wakes
			// it), so only the first frame into an empty queue needs to wake it.
			wake = queue_.bytes() == 0;
			std::vector<uint8_t>& tail = queue_.Tail();
			size_t before = tail.size();
			if (link::Encode(frame, link::Direction::ToBridge, tail)) {
				queue_.Added(tail.size() - before);
			} else {
				unfit = true;
				wake = false;
			}
		}
	}
	if (wake) SetEvent(wake_);
	if (unfit && options_.log) {
		options_.log->Printf("link error: a 0x%02x frame does not fit I2, not sent",
			static_cast<unsigned>(link::TypeOf(frame)));
	}
}

// LinkTransport: the I/O thread

void LinkTransport::Run() {
	for (;;) {
		bool overflowed = false;
		{
			std::lock_guard<std::mutex> hold(lock_);
			if (stopping_) break;
			std::swap(overflowed, overflow_);
		}
		if (overflowed && state_ == State::Up) LinkDown("the bridge stopped reading the link");

		uint32_t now = NowMs();
		switch (state_) {
		case State::Waiting:
			if (Due(now, nextAttemptMs_)) BeginConnect(now);
			break;
		case State::Connecting:
			if (Due(now, connectStartMs_ + kConnectTimeoutMs)) {
				CloseTcp();
				state_ = State::Waiting;
			}
			break;
		case State::Up:
			if (const char* why = Flush()) {
				LinkDown(why);
				continue;
			}
			break;
		}

		WSAEVENT events[] = {wake_, tcpEvent_};
		WSAWaitForMultipleEvents(static_cast<DWORD>(std::size(events)), events, FALSE, WaitMs(NowMs()), FALSE);

		if (state_ != State::Waiting) {
			WSANETWORKEVENTS tcp{};
			WSAEnumNetworkEvents(tcp_, tcpEvent_, &tcp);   // also resets the event
			if (state_ == State::Connecting && (tcp.lNetworkEvents & FD_CONNECT)) {
				if (tcp.iErrorCode[FD_CONNECT_BIT] == 0) {
					OnConnected();
				} else {
					CloseTcp();
					state_ = State::Waiting;
				}
			}
			if (state_ == State::Up) {
				if (tcp.lNetworkEvents & FD_WRITE) writeBlocked_ = false;
				// FD_CLOSE can come with the bridge's last frames (a DENY) still unread, so read before closing.
				if (tcp.lNetworkEvents & (FD_READ | FD_CLOSE)) {
					if (const char* why = Receive()) {
						LinkDown(why);
						continue;
					}
				}
				if (tcp.lNetworkEvents & FD_CLOSE) LinkDown(nullptr);
			}
		}
	}

	if (state_ == State::Up) SendBye();
	CloseTcp();
	state_ = State::Waiting;
}

void LinkTransport::BeginConnect(uint32_t now) {
	connectStartMs_ = now;
	nextAttemptMs_ = now + options_.retryMs;
	tcp_ = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	if (tcp_ == INVALID_SOCKET) return;
	// Frames are small and each is a whole message (a JoinRequest, a SEAT), so send them now instead of batching.
	BOOL noDelay = TRUE;
	setsockopt(tcp_, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&noDelay), sizeof noDelay);
	FailFastOnRefusal(tcp_);
	if (WSAEventSelect(tcp_, tcpEvent_, FD_CONNECT | FD_READ | FD_WRITE | FD_CLOSE) != 0) {
		CloseTcp();
		return;
	}
	if (connect(tcp_, reinterpret_cast<const sockaddr*>(&bridge_), sizeof bridge_) == 0 ||
		WSAGetLastError() == WSAEWOULDBLOCK) {
		state_ = State::Connecting;   // FD_CONNECT reports the outcome either way
	} else {
		CloseTcp();
	}
}

void LinkTransport::OnConnected() {
	state_ = State::Up;
	writeBlocked_ = false;
	sending_.clear();
	sent_ = 0;
	inbox_.clear();
	bool helloFits = false;
	{
		std::lock_guard<std::mutex> hold(lock_);
		queue_.Clear();
		overflow_ = false;
		std::vector<uint8_t>& tail = queue_.Tail();
		size_t before = tail.size();
		helloFits = link::Encode(link::Frame{hello_}, link::Direction::ToBridge, tail);
		queue_.Added(tail.size() - before);
		accepting_ = true;
	}
	if (!helloFits && options_.log) options_.log->Printf("link error: HELLO does not fit I2");
	up_.store(true, std::memory_order_release);
	connects_.fetch_add(1, std::memory_order_acq_rel);
	if (listener_) listener_->OnLinkUp();
}

void LinkTransport::LinkDown(const char* why) {
	bool wasUp = state_ == State::Up;
	CloseTcp();
	{
		std::lock_guard<std::mutex> hold(lock_);
		accepting_ = false;
		overflow_ = false;
		queue_.Clear();
	}
	sending_.clear();
	sent_ = 0;
	inbox_.clear();
	writeBlocked_ = false;
	up_.store(false, std::memory_order_release);
	state_ = State::Waiting;
	nextAttemptMs_ = NowMs() + options_.retryMs;
	if (!wasUp) return;
	if (why && options_.log) options_.log->Printf("link error: %s, reconnecting", why);
	if (listener_) listener_->OnLinkDown();
}

const char* LinkTransport::Flush() {
	for (;;) {
		if (writeBlocked_) return nullptr;
		if (sent_ == sending_.size()) {
			std::lock_guard<std::mutex> hold(lock_);
			if (!queue_.Take(sending_)) return nullptr;
			sent_ = 0;
			continue;
		}
		int n = send(tcp_, reinterpret_cast<const char*>(sending_.data() + sent_),
			static_cast<int>((std::min)(sending_.size() - sent_, static_cast<size_t>(INT_MAX))), 0);
		if (n == SOCKET_ERROR) {
			if (WSAGetLastError() != WSAEWOULDBLOCK) return "send failed";
			writeBlocked_ = true;
			return nullptr;
		}
		sent_ += static_cast<size_t>(n);
	}
}

const char* LinkTransport::Receive() {
	for (;;) {
		size_t at = inbox_.size();
		inbox_.resize(at + kReadChunk);
		int n = recv(tcp_, reinterpret_cast<char*>(inbox_.data() + at), static_cast<int>(kReadChunk), 0);
		inbox_.resize(at + (n > 0 ? static_cast<size_t>(n) : 0));
		if (n == 0) return nullptr;   // the bridge closed; FD_CLOSE ends the link once the frames before it are in
		if (n == SOCKET_ERROR) {
			int error = WSAGetLastError();
			if (error == WSAEWOULDBLOCK) return nullptr;
			return error == WSAECONNRESET ? "the bridge reset the link" : "recv failed";
		}

		// Decode what is whole after each read, so a bridge that sends faster than this thread reads never grows the
		// inbox past a frame and a read chunk.
		size_t used = 0;
		while (used < inbox_.size()) {
			link::Frame frame;
			size_t consumed = 0;
			link::DecodeStatus status =
				link::Decode(inbox_.data() + used, inbox_.size() - used, link::Direction::ToXlive, frame, consumed);
			if (status == link::DecodeStatus::NeedMore) break;
			if (status == link::DecodeStatus::Oversized) return "a frame length out of range";
			if (status == link::DecodeStatus::Malformed) return "a malformed frame";
			used += consumed;
			Dispatch(frame);
		}
		inbox_.erase(inbox_.begin(), inbox_.begin() + static_cast<std::ptrdiff_t>(used));
	}
}

void LinkTransport::Dispatch(const link::Frame& frame) {
	if (!listener_) return;
	ITransportListener& l = *listener_;
	std::visit(Overloaded{
		[&](const link::Seat& f) { l.OnSeat(f); },
		[&](const link::Member& f) { l.OnMember(f); },
		[&](const link::Deny& f) { l.OnDeny(f.reason); },
		[&](const link::Line& f) { l.OnLine(f.seat, f.text); },
		// The game's TCP and session frames (ITransport.hxx: no longer xlive's) are dropped; HELLO, TCP_OPEN,
		// SESSION_PUT and BYE only travel x→b, and Decode never yields them here.
		[](const auto&) {},
	}, frame);
}

void LinkTransport::SendBye() {
	{
		std::lock_guard<std::mutex> hold(lock_);
		accepting_ = false;
		std::vector<uint8_t>& tail = queue_.Tail();
		size_t before = tail.size();
		link::Encode(link::Frame{link::Bye{}}, link::Direction::ToBridge, tail);
		queue_.Added(tail.size() - before);
	}
	uint32_t deadline = NowMs() + kByeFlushMs;
	for (;;) {
		if (Flush()) return;   // the link failed: nothing more to send it
		bool drained = false;
		if (!writeBlocked_ && sent_ == sending_.size()) {
			std::lock_guard<std::mutex> hold(lock_);
			drained = queue_.bytes() == 0;
		}
		if (drained) break;
		uint32_t now = NowMs();
		if (Due(now, deadline)) break;
		WSAWaitForMultipleEvents(1, &tcpEvent_, FALSE, Until(now, deadline), FALSE);
		WSANETWORKEVENTS tcp{};
		WSAEnumNetworkEvents(tcp_, tcpEvent_, &tcp);
		if (tcp.lNetworkEvents & FD_CLOSE) return;
		if (tcp.lNetworkEvents & FD_WRITE) writeBlocked_ = false;
	}
	shutdown(tcp_, SD_SEND);
}

uint32_t LinkTransport::WaitMs(uint32_t now) const {
	switch (state_) {
	case State::Waiting: return Until(now, nextAttemptMs_);
	case State::Connecting: return Until(now, connectStartMs_ + kConnectTimeoutMs);
	case State::Up: return WSA_INFINITE;   // SendFrame, Stop and the socket wake it
	}
	return WSA_INFINITE;
}

void LinkTransport::CloseTcp() {
	if (tcp_ == INVALID_SOCKET) return;
	closesocket(tcp_);
	tcp_ = INVALID_SOCKET;
	WSAResetEvent(tcpEvent_);
}

} // namespace xlive
