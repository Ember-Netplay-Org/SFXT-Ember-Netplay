#include "Context.hxx"

#include <windows.h>

#include <algorithm>
#include <atomic>

namespace xlive {
namespace {

thread_local Context* t_context = nullptr;
std::atomic<Context*> g_process{nullptr};

} // namespace

Context* Context::Current() {
	if (t_context) return t_context;
	return g_process.load(std::memory_order_acquire);
}

void Context::SetProcess(Context* context) { g_process.store(context, std::memory_order_release); }

Context::Scope::Scope(Context& context) : previous_(t_context) { t_context = &context; }

Context::Scope::~Scope() { t_context = previous_; }

void Context::AddListener(ITransportListener* listener) {
	if (std::find(listeners_.begin(), listeners_.end(), listener) == listeners_.end()) listeners_.push_back(listener);
}

void Context::RemoveListener(ITransportListener* listener) {
	listeners_.erase(std::remove(listeners_.begin(), listeners_.end(), listener), listeners_.end());
}

std::string Context::Name() const {
	std::lock_guard<std::mutex> hold(nameLock_);
	return id.name;
}

void Context::SetName(const std::string& name) {
	std::lock_guard<std::mutex> hold(nameLock_);
	id.name = name;
}

void Context::Start(ITransport& bridge) {
	transport = &bridge;
	log.SetClock([&bridge] { return bridge.NowMs(); });
	link::Hello hello;
	hello.pid = GetCurrentProcessId();
	hello.requestedSeat = settings.requestedSeat;
	hello.portBase = settings.portBase;
	hello.xuid = id.xuid;
	hello.name = Name();
	bridge.Start(hello, this);
}

void Context::Stop() {
	if (transport) transport->Stop();
}

void Context::OnLinkUp() {
	log.Printf("link up");
	Each([](ITransportListener& l) { l.OnLinkUp(); });
}

void Context::OnLinkDown() {
	members.OnLinkDown();
	log.Printf("link down");
	Each([](ITransportListener& l) { l.OnLinkDown(); });
}

void Context::OnSeat(const link::Seat& seat) {
	members.OnSeat(seat, id.xuid);
	log.Printf("link seat %u %u", seat.seat, seat.gen);
	Each([&](ITransportListener& l) { l.OnSeat(seat); });
}

void Context::OnMember(const link::Member& member) {
	members.OnMember(member);
	Each([&](ITransportListener& l) { l.OnMember(member); });
}

void Context::OnDeny(link::DenyReason reason) {
	log.Printf("link deny %u", static_cast<unsigned>(reason));
	Each([&](ITransportListener& l) { l.OnDeny(reason); });
}

void Context::OnTcpIncoming(const link::TcpIncoming& f) {
	Each([&](ITransportListener& l) { l.OnTcpIncoming(f); });
}

void Context::OnTcpAccepted(uint32_t conn) {
	Each([&](ITransportListener& l) { l.OnTcpAccepted(conn); });
}

void Context::OnTcpRefused(uint32_t conn) {
	Each([&](ITransportListener& l) { l.OnTcpRefused(conn); });
}

void Context::OnTcpData(uint32_t conn, const uint8_t* bytes, size_t size) {
	Each([&](ITransportListener& l) { l.OnTcpData(conn, bytes, size); });
}

void Context::OnTcpFin(uint32_t conn) {
	Each([&](ITransportListener& l) { l.OnTcpFin(conn); });
}

void Context::OnTcpReset(uint32_t conn) {
	Each([&](ITransportListener& l) { l.OnTcpReset(conn); });
}

void Context::OnSession(uint8_t hostSeat, const link::SessionRecord& record) {
	Each([&](ITransportListener& l) { l.OnSession(hostSeat, record); });
}

void Context::OnSessionDel(uint8_t hostSeat, const XNKID& xnkid) {
	Each([&](ITransportListener& l) { l.OnSessionDel(hostSeat, xnkid); });
}

void Context::OnLine(uint8_t srcSeat, const std::string& utf8) {
	Each([&](ITransportListener& l) { l.OnLine(srcSeat, utf8); });
}

void Context::OnDatagram(link::DatagramKind kind, uint8_t srcSeat, uint16_t srcPort, uint16_t dstPort,
	const uint8_t* payload, size_t size) {
	Each([&](ITransportListener& l) { l.OnDatagram(kind, srcSeat, srcPort, dstPort, payload, size); });
}

} // namespace xlive
