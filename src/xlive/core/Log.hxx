// xlive's log, <SFXT_DATA_DIR>\xlive.log in the game (BUILD_PLAN §2 I10): one line per online-ordinal call,
//   [<ms>] xlive: <Name> <args> -> <ret>
// The e2e verdict and the tests wait on these lines, so their formats are fixed in I10; this class only adds the
// stamp and the prefix. Each Context has its own Log, so tests with several members in one process can read each
// member's lines apart.
#pragma once

#include <sal.h>

#include <cstdint>
#include <functional>
#include <mutex>
#include <string>

namespace xlive {

class Log {
public:
	using Clock = std::function<uint32_t()>;
	using Sink = std::function<void(const std::string& line)>;   // a whole line, without the newline

	~Log();

	// The stamp's clock (the transport's NowMs); without one the stamp is 0.
	void SetClock(Clock clock);
	// Appends to a file (created if missing, shared for reading so tests and the user can tail it). False if it
	// cannot be opened; the log then keeps its previous sink.
	bool OpenFile(const std::wstring& path);
	// Hands every line to sink instead (tests); an empty sink drops lines.
	void SetSink(Sink sink);

	// "[<ms>] xlive: " + the printf-formatted text. Lines over 1 KiB are cut. A line to the file does not allocate,
	// since some calls come many times a frame.
	void Printf(_Printf_format_string_ const char* format, ...);

private:
	void CloseFile();

	std::mutex lock_;
	Clock clock_;
	Sink sink_;
	void* file_ = nullptr;   // a HANDLE; kept out of the header so callers need no windows.h
};

} // namespace xlive
