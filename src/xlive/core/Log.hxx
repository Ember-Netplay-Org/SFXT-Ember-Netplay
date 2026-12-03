// xlive's log, <SFXT_DATA_DIR>\xlive.log in the game: one line per notable ordinal call,
//   [<ms>] xlive: <Name> <args> -> <ret>
// <ms> is the time since the log was made. The Context has the process's one; tests read its lines through a sink.
#pragma once

#include <sal.h>

#include <cstdint>
#include <functional>
#include <mutex>
#include <string>

namespace xlive {

class Log {
public:
	using Sink = std::function<void(const std::string& line)>;   // a whole line, without the newline

	Log();
	~Log();

	// Appends to a file (created if missing, shared for reading so tests and the user can tail it). False if it
	// cannot be opened; the log then keeps its previous sink.
	bool OpenFile(const std::wstring& path);
	// Hands every line to sink instead (tests); an empty sink drops lines.
	void SetSink(Sink sink);
	// True once a file or a sink takes the lines: a line printed before that is lost, so callers that say a thing once
	// wait for it.
	bool Active();

	// "[<ms>] xlive: " + the printf-formatted text. Lines over 1 KiB are cut. A line to the file does not allocate,
	// since some calls come many times a frame.
	void Printf(_Printf_format_string_ const char* format, ...);

private:
	void CloseFile();

	std::mutex lock_;
	Sink sink_;
	uint32_t startMs_;
	void* file_ = nullptr;   // a HANDLE; kept out of the header so callers need no windows.h
};

} // namespace xlive
