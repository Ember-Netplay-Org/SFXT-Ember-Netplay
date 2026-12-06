#include "FastBoot.hxx"

#include "../game/CodeWrite.hxx"

#include <windows.h>

#include <cctype>
#include <cstring>

namespace sfxt::fastboot {
namespace {

bool Eq(const char* a, const char* b) { return a && !strcmp(a, b); }

bool ClassHas(const std::string& name, const char* part) {
	std::string lowered = name;
	for (char& c : lowered) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
	return lowered.find(part) != std::string::npos;
}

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

const Notice* KnownNotice(const std::string& id, unsigned buttons) {
	for (const Notice& n : kNotices) {
		if (n.prefix ? id.compare(0, strlen(n.id), n.id) != 0 : id != n.id) continue;
		const auto kind = static_cast<Buttons>(buttons & 0xFF);
		const bool fits = n.answer == Answer::Decline ? kind == Buttons::YesNo : kind == Buttons::YesNo || kind == Buttons::Ok;
		return fits ? &n : nullptr;
	}
	return nullptr;
}

void NoticeAnswer::Opened(const Notice& notice, uint32_t handle) {
	notice_ = &notice;
	waiting_ = true;
	handle_ = handle;
	idle_ = presses_ = 0;
}

uint32_t NoticeAnswer::Frame(Box box) {
	if (!waiting_) return 0;
	if (box == Box::Gone) waiting_ = false;
	if (box != Box::Idle) return 0;
	if (++idle_ < (presses_ ? kRetryFrames : kIdleFrames)) return 0;
	idle_ = 0;
	waiting_ = ++presses_ < kMaxPresses;
	return PressFor(notice_->answer);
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

bool KeyboardClass(const char* className) {
	return className && ClassHas(className, "keyboard");
}

int PickDevice(const std::vector<Device>& devices) {
	for (size_t i = 0; i < devices.size(); ++i) {
		if (devices[i].connected && devices[i].pressedLast) return static_cast<int>(i);
	}
	int first = -1;
	for (size_t i = 0; i < devices.size(); ++i) {
		if (!devices[i].connected) continue;
		if (!ClassHas(devices[i].className, "keyboard") && !ClassHas(devices[i].className, "mouse")) return static_cast<int>(i);
		if (first < 0) first = static_cast<int>(i);
	}
	return first;
}

int LocalFightDevice(int used, int entryDevice) {
	return used >= 0 && used != entryDevice ? used : -1;
}

bool PadsPlaced::Update(bool layerSettled, bool layerPlaced, const std::array<uint64_t, 4>& reads) {
	if (!layerSettled) return false;
	if (!layerPlaced) return true;
	if (!settled_) {
		settled_ = true;
		since_ = reads;
		return false;
	}
	for (size_t slot = 0; slot < reads.size(); ++slot) {
		if (reads[slot] <= since_[slot]) return false;
	}
	return true;
}

Countdown FreezeCountdown(uint8_t* site) {
	uint8_t* window = site - kCountdownLead;
	uint8_t frozen[sizeof kCountdownStock];
	memcpy(frozen, kCountdownStock, sizeof frozen);
	memcpy(frozen + kCountdownLead, kCountdownFrozen, sizeof kCountdownFrozen);
	if (!memcmp(window, frozen, sizeof frozen)) return Countdown::AlreadyFrozen;
	if (memcmp(window, kCountdownStock, sizeof kCountdownStock)) return Countdown::Unknown;
	// Nothing has run this code yet at DllMain (the exe's entry point comes after every DLL's DllMain).
	return game::WriteCode(site, kCountdownFrozen, sizeof kCountdownFrozen) ? Countdown::Frozen : Countdown::PatchFailed;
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
