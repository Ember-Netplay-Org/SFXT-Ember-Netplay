#pragma once
// A file in the data dir that a test harness writes and the game takes (SFXT_PRESS's press.txt, the developer launch's
// command.txt): a thread of its own looks for it four times a second (HITCH: a file open on the game thread can stall),
// reads it, deletes it and holds its text until the game thread takes it; the file is looked for again only then.
#include <optional>
#include <string>

namespace sfxt {

class PolledFile {
public:
	// Starts the thread; `file` is under the data dir (instance::DataPath).
	explicit PolledFile(const wchar_t* file);
	PolledFile(const PolledFile&) = delete;
	PolledFile& operator=(const PolledFile&) = delete;

	// The text read, once. Any thread.
	std::optional<std::string> Take();

private:
	struct Shared;
	Shared* shared_; // lives as long as the process: its thread never ends
};

} // namespace sfxt
