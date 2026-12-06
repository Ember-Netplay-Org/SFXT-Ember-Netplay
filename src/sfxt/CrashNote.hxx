#pragma once
// A file a crash's "crash:" lines name (CrashRecord): the replay a room match is recording now (ember/ReplayRecording).
// Its "replay: recording" line is written when the match is launched, and a problem report carries only sfxt.log's last
// LogLimit bytes (the library's platform/ProblemReport.hxx, 192 KB): a long match, or a chatty one, can push that line
// out of the tail. The crash's own lines come last in the log, so naming the file there puts it in every report of the
// crash. Set and cleared on the game thread; read by the crash handler, which may take no lock and needs no heap: the
// text sits in a fixed buffer, published by a flag. A path longer than the buffer keeps its end (the file's name).
// Plain code: the unit test runs it.
#include <atomic>
#include <cstddef>
#include <string_view>

namespace sfxt::crash {

class CrashNote {
public:
	static constexpr std::size_t kChars = 520;

	// Notes `text`; an empty one clears the note.
	void Set(std::wstring_view text)
	{
		set_.store(false, std::memory_order_release);
		if (text.empty()) return;
		if (text.size() >= kChars) text.remove_prefix(text.size() - (kChars - 1));
		text.copy(text_, text.size());
		text_[text.size()] = L'\0';
		set_.store(true, std::memory_order_release);
	}
	void Clear() { set_.store(false, std::memory_order_release); }
	// The noted text, or null when none is noted.
	const wchar_t* Get() const { return set_.load(std::memory_order_acquire) ? text_ : nullptr; }

private:
	wchar_t text_[kChars] = {};
	std::atomic<bool> set_{false};
};

// The replay file being recorded, as the crash record reads it. Constant-initialised: the handler never runs a guard.
inline CrashNote& RecordingReplay()
{
	static CrashNote note;
	return note;
}

} // namespace sfxt::crash
