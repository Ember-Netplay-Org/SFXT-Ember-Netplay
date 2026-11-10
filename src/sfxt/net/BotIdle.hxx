// SFXT_BOT_IDLE (I11, 2V2; the e2e harness): the online battles in which this machine's bot (SFXT_BOT) stands still,
// so its fighter loses them and a scenario knows who wins (a room's challenger beating the winner, then winner stays).
// A comma list of this machine's online battle numbers (I10 `e2e: battle <n>`), e.g. "2" or "1,3"; anything else in
// the list is ignored. Header-only, no Windows or game includes.
#pragma once

#include <cstdlib>
#include <string_view>

namespace sfxt::net {

inline bool BotIdles(const char* env, int battle) {
	if (!env || battle <= 0) return false;
	std::string_view list(env);
	while (!list.empty()) {
		const std::size_t comma = list.find(',');
		std::string_view item = list.substr(0, comma);
		list = comma == std::string_view::npos ? std::string_view() : list.substr(comma + 1);
		while (!item.empty() && item.front() == ' ') item.remove_prefix(1);
		while (!item.empty() && item.back() == ' ') item.remove_suffix(1);
		if (item.empty() || item.size() > 6) continue;
		int n = 0;
		bool digits = true;
		for (const char c : item) {
			if (c < '0' || c > '9') digits = false;
			else n = n * 10 + (c - '0');
		}
		if (digits && n == battle) return true;
	}
	return false;
}

} // namespace sfxt::net
