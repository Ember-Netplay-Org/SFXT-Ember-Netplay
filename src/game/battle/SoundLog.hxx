#pragma once

// The sound module's log: one line at a time to a sink the owner of the process gives it (the diagnostics log of a later
// package). Two grades, as the sidecar had them: the lines every run writes (a battle's tally, a warning) and the detail
// lines of SFXT_SOUND_LOG (one per play, stop and real sound) that the audio runs read, which the sink's owner turns on.
// The wording is the sidecar's: the measuring scripts read it. With no sink nothing is formatted. Includes: the standard
// library only.

#include <cstdarg>
#include <cstdio>

namespace sfxt::game {

class SoundLog {
public:
	using Sink = void (*)(const char* line);

	void SetSink(Sink sink, bool detail) {
		sink_ = sink;
		detail_ = detail && sink;
	}
	bool Detailed() const { return detail_; }

	// A line every run writes.
	void operator()(const char* format, ...) const {
		va_list arguments;
		va_start(arguments, format);
		Emit(sink_ != nullptr, format, arguments);
		va_end(arguments);
	}
	// A detail line: only when the sink's owner asked for them.
	void Detail(const char* format, ...) const {
		va_list arguments;
		va_start(arguments, format);
		Emit(detail_, format, arguments);
		va_end(arguments);
	}

private:
	void Emit(bool wanted, const char* format, va_list arguments) const {
		if (!wanted) return;
		char line[512];
		std::vsnprintf(line, sizeof line, format, arguments);
		sink_(line);
	}

	Sink sink_ = nullptr;
	bool detail_ = false;
};

} // namespace sfxt::game
