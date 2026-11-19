#include "EmberNetClient.hxx"

#include <windows.h>

#include <cstdio>
#include <cstring>
#include <type_traits>

#include "Hitch.hxx"
#include "Sfxt.hxx"

namespace sfxt {

EmberNetClient& EmberNetClient::Get() {
	static EmberNetClient client;
	return client;
}

bool EmberNetClient::Resolve() {
	if (settled_.load(std::memory_order_acquire)) return version_ != nullptr;
	std::lock_guard<std::mutex> lock(resolving_);
	if (settled_.load(std::memory_order_relaxed)) return version_ != nullptr;
	HMODULE xlive = GetModuleHandleW(L"xlive.dll");
	if (!xlive) return false; // not loaded yet: the next call looks again
	auto find = [xlive](auto& fn, const char* name) {
		fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(GetProcAddress(xlive, name));
		return fn != nullptr;
	};
	// Every one, so a call never meets a null pointer: an xlive.dll with only some is not Ember's (I6 is frozen).
	const bool all = find(version_, "EmberNet_Version") && find(self_, "EmberNet_Self") && find(members_, "EmberNet_Members") &&
	                 find(sendLine_, "EmberNet_SendLine") && find(pollLine_, "EmberNet_PollLine") &&
	                 find(portBase_, "EmberNet_PortBase") && find(sessionStarts_, "EmberNet_SessionStarts");
	if (all) {
		find(acceptRoomInvite_, "EmberNet_AcceptRoomInvite"); // HOOKS, optional (I6)
		find(setName_, "EmberNet_SetName");                   // NAME, optional (I6)
		Log("online: xlive.dll is Ember's (EmberNet v%d%s%s)", version_(), acceptRoomInvite_ ? "" : ", no room invite",
		    setName_ ? "" : ", no rename");
	}
	else {
		Log(version_ ? "online: xlive.dll has only part of EmberNet; legacy room" : "online: xlive.dll has no EmberNet; legacy room");
		version_ = nullptr;
		self_ = nullptr;
		members_ = nullptr;
		sendLine_ = nullptr;
		pollLine_ = nullptr;
		portBase_ = nullptr;
		sessionStarts_ = nullptr;
	}
	settled_.store(true, std::memory_order_release);
	return all;
}

int EmberNetClient::Version() { return Resolve() ? version_() : 0; }

// The calls into xlive take its room's locks, which its link thread also holds: timed as the link (HITCH).
bool EmberNetClient::Self(EmberNetMember& out) {
	const hitch::Timer timer(net::FramePart::Link);
	return Resolve() && self_(&out) == 1;
}

int EmberNetClient::Members(EmberNetMember* out, int max) {
	const hitch::Timer timer(net::FramePart::Link);
	return Resolve() ? members_(out, max) : 0;
}

bool EmberNetClient::SendLine(int seat, const char* utf8) {
	const hitch::Timer timer(net::FramePart::Link);
	return Resolve() && sendLine_(seat, utf8) == 0;
}

bool EmberNetClient::PollLine(int& fromSeat, std::string& line) {
	const hitch::Timer timer(net::FramePart::Link);
	// I8 lines are short ("sum <key> <frame> <checksum>"); the link frame caps a line far above this.
	char buffer[2048];
	if (!Resolve() || pollLine_(&fromSeat, buffer, sizeof buffer) != 1) return false;
	buffer[sizeof buffer - 1] = 0;
	line = buffer;
	return true;
}

int EmberNetClient::PortBase() { return Resolve() ? portBase_() : 0; }

int EmberNetClient::SessionStarts() { return Resolve() ? sessionStarts_() : 0; }

int EmberNetClient::AcceptRoomInvite() {
	const hitch::Timer timer(net::FramePart::Link);
	return Resolve() && acceptRoomInvite_ ? acceptRoomInvite_() : -2;
}

int EmberNetClient::SetName(const std::string& name) {
	const hitch::Timer timer(net::FramePart::Link);
	return Resolve() && setName_ ? setName_(name.c_str()) : -2;
}

bool NativeOnlineEnabled(const char* nativeOnlineEnv, int emberNetVersion) {
	return emberNetVersion > 0 && !(nativeOnlineEnv && !strcmp(nativeOnlineEnv, "0"));
}

OnlineItem ChooseOnlineItem(const char* nativeOnlineEnv, int emberNetVersion, bool seated) {
	return NativeOnlineEnabled(nativeOnlineEnv, emberNetVersion) && seated ? OnlineItem::Native : OnlineItem::RoomOverlay;
}

std::string FormatIna(unsigned ina) {
	unsigned char b[4];
	memcpy(b, &ina, sizeof b);
	char text[16];
	sprintf_s(text, "%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
	return text;
}

void PollOnlineSeat() {
	constexpr DWORD kEveryMs = 500;
	static DWORD lastAsked;
	static int loggedSeat = -1, loggedGen = -1;
	const DWORD now = GetTickCount();
	if (now - lastAsked < kEveryMs) return;
	lastAsked = now;
	EmberNetMember self{};
	if (!EmberNetClient::Get().Self(self) || (self.seat == loggedSeat && self.gen == loggedGen)) return;
	loggedSeat = self.seat;
	loggedGen = self.gen;
	Log("online: seat %d gen %d ina %s", self.seat, self.gen, FormatIna(self.ina).c_str());
}

} // namespace sfxt
