// XUserFindUsers' (5377) answer, apart from where the names come from (ApiUser.cxx): the reply the game's gamertag
// cache reads (C 0x7A7E90): +0 the count, +4 a pointer to the found entries, which follow the header in the caller's
// buffer (8 + 24 n bytes, as the driver C 0x7A7AB0 sizes it), 24 bytes each with the name at +8. A request with an
// XUID asks for its name; one with XUID 0 and a name asks for the XUID ("Search by Gamertag"). Only found players are
// written, in request order.
#pragma once

#include "XliveTypes.hxx"

#include <cstring>
#include <optional>
#include <string>

namespace xlive {

// nameOf(xuid) -> optional<string>, xuidOf(name) -> optional<uint64_t>. Returns the win32 result.
template <typename NameOf, typename XuidOf>
DWORD AnswerFindUsers(DWORD count, const FIND_USER_INFO* requests, DWORD cbResults, FIND_USERS_RESPONSE* results,
	NameOf nameOf, XuidOf xuidOf) {
	if (!results || (count && !requests)) return ERROR_INVALID_PARAMETER;
	if (cbResults < sizeof(FIND_USERS_RESPONSE) + static_cast<unsigned long long>(count) * sizeof(FIND_USER_INFO))
		return ERROR_INSUFFICIENT_BUFFER;
	auto* found = reinterpret_cast<FIND_USER_INFO*>(results + 1);
	std::memset(found, 0, count * sizeof(FIND_USER_INFO));
	DWORD n = 0;
	for (DWORD i = 0; i < count; ++i) {
		const FIND_USER_INFO& request = requests[i];
		uint64_t xuid = request.qwUserId;
		std::optional<std::string> name;
		if (xuid) {
			name = nameOf(xuid);
		} else {
			const std::string asked(request.szGamerTag, strnlen(request.szGamerTag, sizeof request.szGamerTag));
			if (asked.empty()) continue;
			if (const std::optional<uint64_t> match = xuidOf(asked)) {
				xuid = *match;
				name = nameOf(xuid);
				if (!name) name = asked;
			}
		}
		if (!xuid || !name || name->empty()) continue;
		found[n].qwUserId = xuid;
		strncpy_s(found[n].szGamerTag, name->c_str(), _TRUNCATE);
		++n;
	}
	results->dwResults = n;
	results->pUsers = found;
	return ERROR_SUCCESS;
}

} // namespace xlive
