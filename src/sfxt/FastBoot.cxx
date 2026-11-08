#include "FastBoot.hxx"

#include <windows.h>

#include <cctype>
#include <cstring>

namespace sfxt::fastboot {
namespace {

bool Eq(const char* a, const char* b) { return a && !strcmp(a, b); }

} // namespace

bool Enabled(const char* env) { return !Eq(env, "0"); }

bool SkipsIntro(const char* state, const char* kind, const char* message) {
	return Eq(state, "AutoSave") && Eq(kind, "Transit") && Eq(message, "Next");
}

Leave LeavesAdvertise(const char* state, const char* kind, const char* message) {
	if (!Eq(state, "Advertise") || !Eq(kind, "Transit")) return Leave::No;
	if (Eq(message, "Next")) return Leave::MainMenu;
	if (Eq(message, "Invitation")) return Leave::Invitation;
	return Leave::No;
}

void Press::AtTitle() {
	if (done_ || armed_ || presses_ >= kMaxPresses) return;
	if (presses_ && ++sinceArm_ < kRearmFrames) return;
	armed_ = true;
	sinceArm_ = 0;
}

void Press::Taken() {
	if (!armed_) return;
	armed_ = false;
	++presses_;
}

void Press::Done() {
	done_ = true;
	armed_ = false;
}

int PickPad(const int (&devices)[4]) {
	for (int i = 0; i < 4; ++i)
		if (devices[i] >= 0) return i;
	return -1;
}

int PickDevice(const std::string* classNames, const bool* connected, size_t count) {
	auto has = [](std::string name, const char* part) {
		for (char& c : name) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
		return name.find(part) != std::string::npos;
	};
	int first = -1;
	for (size_t i = 0; i < count; ++i) {
		if (!connected[i]) continue;
		if (!has(classNames[i], "keyboard") && !has(classNames[i], "mouse")) return static_cast<int>(i);
		if (first < 0) first = static_cast<int>(i);
	}
	return first;
}

Countdown FreezeCountdown(uint8_t* site) {
	uint8_t* window = site - kCountdownLead;
	uint8_t frozen[sizeof kCountdownStock];
	memcpy(frozen, kCountdownStock, sizeof frozen);
	memcpy(frozen + kCountdownLead, kCountdownFrozen, sizeof kCountdownFrozen);
	if (!memcmp(window, frozen, sizeof frozen)) return Countdown::AlreadyFrozen;
	if (memcmp(window, kCountdownStock, sizeof kCountdownStock)) return Countdown::Unknown;
	// .text is read-execute: open the two bytes, write them, put the protection back. Nothing has run this code yet
	// at DllMain (the exe's entry point comes after every DLL's DllMain).
	DWORD protect;
	if (!VirtualProtect(site, sizeof kCountdownFrozen, PAGE_EXECUTE_READWRITE, &protect)) return Countdown::PatchFailed;
	memcpy(site, kCountdownFrozen, sizeof kCountdownFrozen);
	VirtualProtect(site, sizeof kCountdownFrozen, protect, &protect);
	FlushInstructionCache(GetCurrentProcess(), site, sizeof kCountdownFrozen);
	return Countdown::Frozen;
}

std::string SetEnvValue(const std::string& text, const std::string& key, const std::string& value) {
	const std::string eol = text.find("\r\n") != std::string::npos ? "\r\n" : "\n";
	const std::string line = key + "=" + value;
	std::string out;
	bool written = false;
	size_t start = 0;
	while (start < text.size()) {
		size_t end = text.find('\n', start);
		const size_t next = end == std::string::npos ? text.size() : end + 1;
		if (end == std::string::npos) end = text.size();
		std::string body = text.substr(start, end - start);
		if (!body.empty() && body.back() == '\r') body.pop_back();
		// The launcher's reading: KEY=VALUE, a '#' first is a comment.
		const bool ours = body.size() > key.size() && !body.compare(0, key.size(), key) && body[key.size()] == '=';
		if (!ours) out.append(text, start, next - start);
		else if (!written) {
			out += line + text.substr(start + body.size(), next - start - body.size()); // its own line end
			written = true;
		}
		start = next;
	}
	if (!written) {
		if (!out.empty() && out.back() != '\n') out += eol;
		out += line + eol;
	}
	return out;
}

} // namespace sfxt::fastboot
