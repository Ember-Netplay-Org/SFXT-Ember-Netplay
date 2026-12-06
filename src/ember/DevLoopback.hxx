#pragma once

// Where the dev room may act (docs/guides/DEV_SWITCHES.md): the dev room's public-room and trust steps (DevPublicRoom)
// create rooms, join rooms and trust a service for real, so a lab build may take them only against a service on this
// PC. A build left on the default origin would create rooms on production and join real players' rooms.
//
// An origin is loopback when it is http or https, names exactly 127.0.0.1, localhost or [::1], and has at most a port
// after it: no user name, no path, no longer host name that merely begins with one of them.

#include <string_view>

namespace sfxte {

inline bool IsLoopbackOrigin(std::string_view origin)
{
	for (const std::string_view scheme : {std::string_view("http://"), std::string_view("https://")}) {
		if (origin.substr(0, scheme.size()) != scheme) continue;
		std::string_view rest = origin.substr(scheme.size());
		for (const std::string_view host : {std::string_view("127.0.0.1"), std::string_view("localhost"), std::string_view("[::1]")}) {
			if (rest.substr(0, host.size()) != host) continue;
			rest.remove_prefix(host.size());
			if (rest.empty()) return true;
			if (rest.size() < 2 || rest.front() != ':' || rest.size() > 6) return false;
			rest.remove_prefix(1);
			for (const char digit : rest)
				if (digit < '0' || digit > '9') return false;
			return true;
		}
		return false;
	}
	return false;
}

} // namespace sfxte
