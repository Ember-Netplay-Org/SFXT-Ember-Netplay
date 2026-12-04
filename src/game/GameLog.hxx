#pragma once

// The game layer's log lines (src/game sees neither the sidecar's log nor the library's): one sink for the process, which
// the sidecar sets to its own log before it installs any hook. Without a sink a line goes nowhere. Includes: the C++
// library alone.

namespace sfxt::game {

using LogSink = void (*)(const char* line);

// Once, before the hooks go in.
void SetGameLog(LogSink sink);

// printf-style; one line, without its newline.
void GameLog(const char* format, ...);

} // namespace sfxt::game
