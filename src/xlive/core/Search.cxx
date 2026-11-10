// XSessionSearchEx (5319) and XSessionSearchByID (5320), answered from the room's cached SESSION records (D10, D11).
//
// Results are laid out in the caller's buffer, as LIVE does: the header, the 92-B result array, then each result's
// properties, contexts and string/binary values, every block 8-aligned from the buffer start. A result is the host's
// session info, slots, contexts and properties, plus the host's XUID (0x20008007) and name (0x40008109), which real
// LIVE adds and the lobby list reads (XLIVE_API §1.7).
//
// A guest in an Ember room searches for its room host's session (FLOW: after the host's `lobby open` line). That line
// and the host's SESSION_PUT travel apart, so the search may come first: test PC run 20261109-2340-room-battle r7, i1
// searched 0.7 s after the host's XSessionModify and got 0 (`Could not find a lobby to join`, a dialog that waits for
// a press). Such a search waits for the room host's record instead of answering 0 at once (XLIVE_API §6.2).
#include "Api.hxx"
#include "Log.hxx"
#include "Overlapped.hxx"
#include "Session.hxx"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <memory>
#include <string>
#include <tuple>

namespace xlive {
namespace {

// The ids a search must match exactly when the game passes them; every other id is ignored, since the XLAST query
// filters are not reproduced (XLIVE_API §6, open question 1).
constexpr DWORD kFilterContexts[] = {kContextGameType, kContextGameMode};
constexpr DWORD kFilterProperties[] = {kPropertyVersion};
// The first call's per-result budget for contexts, properties and values. The host sets about 16 contexts and 5
// properties (XLIVE_API §4), the two LIVE properties and the host name come on top: this is twice that and more,
// and the second call still takes only as many results as fit.
constexpr size_t kNominalResultStorage = 32 * sizeof(XUSER_PROPERTY) + 32 * sizeof(XUSER_CONTEXT) + 512;
constexpr size_t kAlign = 8;

constexpr size_t Align(size_t n) { return (n + kAlign - 1) & ~(kAlign - 1); }

template <size_t N>
bool IsFiltered(const DWORD (&ids)[N], DWORD id) {
	return std::find(std::begin(ids), std::end(ids), id) != std::end(ids);
}

bool MatchesFilters(const SearchQuery& query, const link::SessionRecord& record) {
	for (const link::SessionContext& want : query.contexts) {
		if (!IsFiltered(kFilterContexts, want.id)) continue;
		auto have = std::find_if(record.contexts.begin(), record.contexts.end(),
			[&](const link::SessionContext& c) { return c.id == want.id; });
		if (have == record.contexts.end() || have->value != want.value) return false;
	}
	for (const link::SessionProperty& want : query.properties) {
		if (!IsFiltered(kFilterProperties, want.id)) continue;
		auto have = std::find_if(record.properties.begin(), record.properties.end(),
			[&](const link::SessionProperty& p) { return p.id == want.id; });
		if (have == record.properties.end() || have->type != want.type || have->value != want.value) return false;
	}
	return true;
}

bool HasPayload(BYTE type) { return type == XUSER_DATA_TYPE_UNICODE || type == XUSER_DATA_TYPE_BINARY; }

// The bytes a result needs after the result array.
size_t StorageOf(const SearchResultView& view) {
	size_t n = view.properties.size() * sizeof(XUSER_PROPERTY) + view.contexts.size() * sizeof(XUSER_CONTEXT);
	for (const link::SessionProperty& p : view.properties) {
		if (HasPayload(p.type)) n += Align(p.value.size());
	}
	return n;
}

size_t HeaderAndArray(size_t results) {
	return Align(sizeof(XSESSION_SEARCHRESULT_HEADER) + results * sizeof(XSESSION_SEARCHRESULT));
}

DWORD Open(uint32_t max, uint32_t filled) { return max > filled ? max - filled : 0; }

link::SessionProperty Utf16Property(DWORD id, const std::string& ascii) {
	link::SessionProperty p;
	p.id = id;
	p.type = XUSER_DATA_TYPE_UNICODE;
	for (char c : ascii) {   // member names are ASCII (I1), so each char is one UTF-16LE unit
		p.value.push_back(static_cast<uint8_t>(c));
		p.value.push_back(0);
	}
	p.value.push_back(0);
	p.value.push_back(0);
	return p;
}

// Writes a value into the union; a string or binary value goes at storage, which advances past it.
void WriteValue(const link::SessionProperty& p, XUSER_DATA& out, uint8_t*& storage) {
	out.type = p.type;
	if (HasPayload(p.type)) {
		const DWORD size = static_cast<DWORD>(p.value.size());
		if (size) std::memcpy(storage, p.value.data(), size);
		if (p.type == XUSER_DATA_TYPE_UNICODE) {
			out.string.cbData = size;
			out.string.pwszData = size ? reinterpret_cast<LPWSTR>(storage) : nullptr;
		} else {
			out.binary.cbData = size;
			out.binary.pbData = size ? storage : nullptr;
		}
		storage += Align(size);
		return;
	}
	// Fixed-size values: as many LE bytes as the record holds, at most the union's 8.
	std::memcpy(&out.i64Data, p.value.data(), (std::min)(p.value.size(), sizeof out.i64Data));
}

void WriteResult(const SearchResultView& view, XSESSION_SEARCHRESULT& out, uint8_t*& storage) {
	out.info = view.info;
	out.dwOpenPublicSlots = view.openPublic;
	out.dwOpenPrivateSlots = view.openPrivate;
	out.dwFilledPublicSlots = view.filledPublic;
	out.dwFilledPrivateSlots = view.filledPrivate;
	out.cProperties = static_cast<DWORD>(view.properties.size());
	out.cContexts = static_cast<DWORD>(view.contexts.size());
	out.pProperties = view.properties.empty() ? nullptr : reinterpret_cast<XUSER_PROPERTY*>(storage);
	storage += view.properties.size() * sizeof(XUSER_PROPERTY);
	out.pContexts = view.contexts.empty() ? nullptr : reinterpret_cast<XUSER_CONTEXT*>(storage);
	storage += view.contexts.size() * sizeof(XUSER_CONTEXT);
	for (size_t i = 0; i < view.properties.size(); ++i) {
		out.pProperties[i].dwPropertyId = view.properties[i].id;
		WriteValue(view.properties[i], out.pProperties[i].value, storage);
	}
	for (size_t i = 0; i < view.contexts.size(); ++i) {
		out.pContexts[i].dwContextId = view.contexts[i].id;
		out.pContexts[i].dwValue = view.contexts[i].value;
	}
}

// The first filter a record fails, "" when it passes them all.
std::string FailedFilter(const SearchQuery& query, const link::SessionRecord& record) {
	char text[96];
	for (const link::SessionContext& want : query.contexts) {
		if (!IsFiltered(kFilterContexts, want.id)) continue;
		auto have = std::find_if(record.contexts.begin(), record.contexts.end(),
			[&](const link::SessionContext& c) { return c.id == want.id; });
		if (have == record.contexts.end()) {
			std::snprintf(text, sizeof text, "context 0x%08lx missing (asked %lu)", static_cast<unsigned long>(want.id),
				static_cast<unsigned long>(want.value));
			return text;
		}
		if (have->value != want.value) {
			std::snprintf(text, sizeof text, "context 0x%08lx is %lu, asked %lu", static_cast<unsigned long>(want.id),
				static_cast<unsigned long>(have->value), static_cast<unsigned long>(want.value));
			return text;
		}
	}
	for (const link::SessionProperty& want : query.properties) {
		if (!IsFiltered(kFilterProperties, want.id)) continue;
		auto have = std::find_if(record.properties.begin(), record.properties.end(),
			[&](const link::SessionProperty& p) { return p.id == want.id; });
		if (have == record.properties.end() || have->type != want.type || have->value != want.value) {
			std::snprintf(text, sizeof text, "property 0x%08lx differs", static_cast<unsigned long>(want.id));
			return text;
		}
	}
	return {};
}

} // namespace

bool SessionModule::HasRoomHostSession() const {
	return std::any_of(room_.begin(), room_.end(), [](const RemoteSession& r) { return r.hostSeat == kRoomHostSeat; });
}

bool SessionModule::AwaitsRoomHost() const {
	// Only inside an Ember room, and not on the room host itself: outside one nothing changes.
	const std::optional<MemberRecord> self = context_.members.Self();
	if (!self || self->seat == kRoomHostSeat) return false;
	std::lock_guard<std::mutex> hold(lock_);
	return !HasRoomHostSession();
}

std::string SessionModule::NoResultReason(const SearchQuery& query) const {
	const std::optional<MemberRecord> self = context_.members.Self();
	std::vector<RemoteSession> room;
	{
		std::lock_guard<std::mutex> hold(lock_);
		room = room_;
	}
	if (room.empty()) return "no session cached from the room";
	std::string why = std::to_string(room.size()) + " cached:";
	for (const RemoteSession& r : room) {
		why += " seat " + std::to_string(r.hostSeat) + " ";
		if (self && r.hostSeat == self->seat) why += "is ours";
		else if (query.id && r.record.xnkid != *query.id) why += "has another id";
		else if (!query.id && (r.record.flags & kSessionHiddenMask)) why += "is closed (0x300)";
		else if (const std::string f = query.id ? std::string() : FailedFilter(query, r.record); !f.empty()) why += f;
		else if (!context_.members.BySeat(r.hostSeat)) why += "host not up";
		else why += "matches (no room in the buffer)";
		why += ";";
	}
	return why;
}

DWORD SessionModule::SearchForGame(const SearchQuery& query, DWORD* cb, XSESSION_SEARCHRESULT_HEADER* results,
	PXOVERLAPPED ov, const std::string& what) {
	const auto finish = [this, query, cb, results, what](DWORD waitedMs, const char* waited) {
		DWORD count = 0;
		const DWORD r = Search(query, cb, results, &count);
		std::string line = what + " results " + std::to_string(count);
		if (waited) line += " after " + std::to_string(waitedMs) + " ms (" + waited + ")";
		if (r == ERROR_SUCCESS && !count) line += ": " + NoResultReason(query);
		return std::make_pair(r, line);
	};
	// The size call, or a buffer too short for the header: answered at once (XLIVE_API §3).
	if (!cb || !results || *cb < sizeof(XSESSION_SEARCHRESULT_HEADER) || !AwaitsRoomHost()) {
		auto [r, line] = finish(0, nullptr);
		const DWORD ret = r == ERROR_SUCCESS ? CompleteOverlapped(ov, r) : r;
		log().Printf("%s -> %u", line.c_str(), ret);
		return ret;
	}
	log().Printf("%s: no session of the room host (seat %u) cached yet: waiting up to %lu ms for it", what.c_str(), kRoomHostSeat,
		static_cast<unsigned long>(roomHostWaitMs_));
	const auto wait = [this]() {
		const auto start = std::chrono::steady_clock::now();
		std::unique_lock<std::mutex> hold(lock_);
		const bool came = roomChanged_.wait_for(hold, std::chrono::milliseconds(roomHostWaitMs_),
			[this] { return stopping_ || HasRoomHostSession(); }) && !stopping_;
		const auto waited = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start);
		return std::make_pair(static_cast<DWORD>(waited.count()), came);
	};
	if (!ov) {
		const auto [ms, came] = wait();
		auto [r, line] = finish(ms, came ? "the room host's session came" : "none came");
		log().Printf("%s -> %u", line.c_str(), r);
		return r;
	}
	// Pending until the host's record comes: the game polls InternalLow (Overlapped.hxx), so it is set before return.
	// The entry lets XCancelOverlapped stop the waiter from writing into the buffer and ov (CancelSearch).
	auto entry = std::make_shared<PendingSearch>();
	entry->ov = ov;
	{
		std::lock_guard<std::mutex> hold(searchLock_);
		pendingSearches_.push_back(entry);
	}
	InterlockedExchange(reinterpret_cast<volatile LONG*>(&ov->InternalLow), static_cast<LONG>(kErrorIoPending));
	std::lock_guard<std::mutex> hold(lock_);
	waiters_.emplace_back([this, entry, wait, finish, what] {
		const auto [ms, came] = wait();
		bool cancelled = false;
		DWORD r = ERROR_SUCCESS;
		std::string line;
		{
			// Held across the buffer write and the completion: a cancel either comes first or finds the op done.
			std::lock_guard<std::mutex> hold(searchLock_);
			cancelled = entry->cancelled;
			pendingSearches_.erase(std::remove(pendingSearches_.begin(), pendingSearches_.end(), entry), pendingSearches_.end());
			if (!cancelled) {
				std::tie(r, line) = finish(ms, came ? "the room host's session came" : "none came");
				CompleteOverlapped(entry->ov, r);
			}
		}
		if (cancelled) log().Printf("%s: cancelled after %u ms, not completed", what.c_str(), ms);
		else log().Printf("%s -> %u (completed)", line.c_str(), r);
	});
	return kErrorIoPending;
}

bool SessionModule::CancelSearch(PXOVERLAPPED ov) {
	if (!ov) return false;
	bool any = false;
	{
		std::lock_guard<std::mutex> hold(searchLock_);
		for (const std::shared_ptr<PendingSearch>& p : pendingSearches_) {
			if (p->ov != ov || p->cancelled) continue;
			p->cancelled = true;
			any = true;
		}
	}
	if (any) log().Printf("search on overlapped %p cancelled: its waiter will not complete it", static_cast<void*>(ov));
	return any;
}

std::vector<SearchResultView> SessionModule::Matches(const SearchQuery& query) const {
	const DWORD limit = query.id ? 1 : (std::min)(query.numResults, kMaxSearchResults);
	std::optional<MemberRecord> self = context_.members.Self();
	std::vector<SearchResultView> views;
	std::lock_guard<std::mutex> hold(lock_);
	for (const RemoteSession& r : room_) {
		if (views.size() >= limit) break;
		if (self && r.hostSeat == self->seat) continue;   // our own session is not one to join
		if (query.id) {
			if (r.record.xnkid != *query.id) continue;
		} else if ((r.record.flags & kSessionHiddenMask) || !MatchesFilters(query, r.record)) {
			continue;
		}
		// The host's address comes from the room, never from the record: an advertisement outliving its host (a
		// SESSION_DEL still in flight) is no result.
		std::optional<MemberRecord> host = context_.members.BySeat(r.hostSeat);
		if (!host) continue;
		SearchResultView v;
		v.info.sessionID = r.record.xnkid;
		v.info.hostAddress = host->xnaddr;
		v.info.keyExchangeKey = r.record.xnkey;
		v.filledPublic = r.record.filledPublic;
		v.filledPrivate = r.record.filledPrivate;
		v.openPublic = Open(r.record.maxPublic, r.record.filledPublic);
		v.openPrivate = Open(r.record.maxPrivate, r.record.filledPrivate);
		v.contexts = r.record.contexts;
		for (const link::SessionProperty& p : r.record.properties) {
			if (p.id != kPropertyGamerPuid && p.id != kPropertyGamerHostname) v.properties.push_back(p);
		}
		link::SessionProperty puid;
		puid.id = kPropertyGamerPuid;
		puid.type = XUSER_DATA_TYPE_INT64;
		puid.value.resize(sizeof host->xuid);
		std::memcpy(puid.value.data(), &host->xuid, sizeof host->xuid);
		v.properties.push_back(puid);
		v.properties.push_back(Utf16Property(kPropertyGamerHostname, host->name));
		views.push_back(std::move(v));
	}
	return views;
}

DWORD SessionModule::Search(const SearchQuery& query, DWORD* cb, XSESSION_SEARCHRESULT_HEADER* results,
	DWORD* count) const {
	if (!cb) return ERROR_INVALID_PARAMETER;
	if (count) *count = 0;
	std::vector<SearchResultView> views = Matches(query);
	if (!results || *cb < HeaderAndArray(0)) {
		// Sized for the worst case: the room may gain sessions before the second call (XLIVE_API §3).
		const size_t slots = query.id ? 1 : (std::min)(query.numResults, kMaxSearchResults);
		size_t perResult = kNominalResultStorage;
		for (const SearchResultView& v : views) perResult = (std::max)(perResult, StorageOf(v));
		*cb = static_cast<DWORD>(HeaderAndArray(slots) + slots * perResult);
		return kErrorInsufficientBuffer;
	}
	// As many whole results as the buffer holds.
	size_t fit = views.size();
	size_t need = 0;
	for (;; --fit) {
		need = HeaderAndArray(fit);
		for (size_t i = 0; i < fit; ++i) need += StorageOf(views[i]);
		if (need <= *cb) break;   // fit 0 always does: *cb holds the header
	}
	uint8_t* base = reinterpret_cast<uint8_t*>(results);
	std::memset(base, 0, need);   // the padding and the unused union bytes too
	results->dwSearchResults = static_cast<DWORD>(fit);
	results->pResults = fit ? reinterpret_cast<XSESSION_SEARCHRESULT*>(base + sizeof *results) : nullptr;
	uint8_t* storage = base + HeaderAndArray(fit);
	for (size_t i = 0; i < fit; ++i) WriteResult(views[i], results->pResults[i], storage);
	if (count) *count = static_cast<DWORD>(fit);
	return ERROR_SUCCESS;
}

} // namespace xlive

namespace xlive::api {

// The second call completes like any op, or stays pending while a guest in an Ember room waits for its room host's
// session (SessionModule::SearchForGame); the size call answers 122 at once, without the overlapped (XLIVE_API §3).
DWORD XSessionSearchEx(DWORD dwProcedureIndex, DWORD dwUserIndex, DWORD dwNumResults, DWORD dwNumUsers,
	WORD wNumProperties, WORD wNumContexts, XUSER_PROPERTY* pSearchProperties, XUSER_CONTEXT* pSearchContexts,
	DWORD* pcbResultsBuffer, XSESSION_SEARCHRESULT_HEADER* pSearchResults, PXOVERLAPPED pXOverlapped) {
	(void)dwUserIndex;
	(void)dwNumUsers;
	SessionModule* m = CurrentSessions();
	if (!m) return kErrorNotInitialised;
	if ((wNumProperties && !pSearchProperties) || (wNumContexts && !pSearchContexts)) return ERROR_INVALID_PARAMETER;
	SearchQuery query;
	query.numResults = dwNumResults;
	for (WORD i = 0; i < wNumContexts; ++i) {
		query.contexts.push_back(link::SessionContext{pSearchContexts[i].dwContextId, pSearchContexts[i].dwValue});
	}
	for (WORD i = 0; i < wNumProperties; ++i) {
		query.properties.push_back(PropertyFromUserData(pSearchProperties[i].dwPropertyId, pSearchProperties[i].value));
	}
	return m->SearchForGame(query, pcbResultsBuffer, pSearchResults, pXOverlapped,
		"XSessionSearchEx proc " + std::to_string(dwProcedureIndex));
}

DWORD XSessionSearchByID(XNKID sessionID, DWORD dwUserIndex, DWORD* pcbResultsBuffer,
	XSESSION_SEARCHRESULT_HEADER* pSearchResults, PXOVERLAPPED pXOverlapped) {
	(void)dwUserIndex;
	SessionModule* m = CurrentSessions();
	if (!m) return kErrorNotInitialised;
	SearchQuery query;
	query.numResults = 1;
	query.id = sessionID;
	return m->SearchForGame(query, pcbResultsBuffer, pSearchResults, pXOverlapped, "XSessionSearchByID");
}

} // namespace xlive::api