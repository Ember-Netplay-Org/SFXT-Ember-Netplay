#include "Crash.hxx"

#include <cstdio>

namespace xlive::crash {
namespace {

constexpr uint32_t kErrorInvalidParameter = 87;
constexpr uint32_t kInvalidArg = 0x80070057;    // E_INVALIDARG, also HRESULT_FROM_WIN32(ERROR_INVALID_PARAMETER)
constexpr uint32_t kPointer = 0x80004003;       // E_POINTER

} // namespace

bool IsMisuse(uint32_t result) { return result == kErrorInvalidParameter || result == kInvalidArg || result == kPointer; }

std::string MisuseText(const char* name, int ordinal, uint32_t result) {
	char text[160];
	std::snprintf(text, sizeof text, "%s (ordinal %d) -> 0x%08x", name ? name : "?", ordinal, result);
	return text;
}

void Misuse::SetSink(Sink sink) {
	std::lock_guard<std::mutex> hold(lock_);
	sink_ = sink;
}

bool Misuse::Check(Log* log, const char* name, int ordinal, uint32_t result) {
	if (!IsMisuse(result)) return false;
	Sink sink = nullptr;
	{
		std::lock_guard<std::mutex> hold(lock_);
		if (!reported_.insert(ordinal).second) return true;
		sink = sink_;
	}
	const std::string text = MisuseText(name, ordinal, result);
	if (log) log->Printf("misuse %s", text.c_str());
	if (sink) sink("xlive misuse", text.c_str());
	return true;
}

size_t Misuse::Reported() const {
	std::lock_guard<std::mutex> hold(lock_);
	return reported_.size();
}

Misuse& Misuse::Process() {
	static Misuse misuse;
	return misuse;
}

} // namespace xlive::crash
