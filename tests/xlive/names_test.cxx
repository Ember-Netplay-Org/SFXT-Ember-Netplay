// Replay names (research sfxt-replay-names 2026-11-22): XUserFindUsers (5377) answers the game's gamertag cache.
// The reply is checked byte for byte as the poll (C 0x7A7E90) reads it: +0 the count, +4 a pointer to 24-byte entries
// that follow the header, the name at +8 of each. Names come from this PC, then the room's members (one who left
// included), then the name book, which survives a restart in its file. Async: 997 with the result already in the
// overlapped, as every Ember op.
#include "FindUsers.hxx"
#include "NameBook.hxx"
#include "Overlapped.hxx"
#include "session_peer.hxx"
#include "test_support.hxx"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace xlive;
using xlive::fake::FakeHub;
using xlive::test::Peer;

namespace {

constexpr uint64_t kSelf = 0x0009146F799B2DB7ull, kOther = 0x00094863D285942Dull, kOld = 0x0009000000000BADull,
                   kUnknown = 0x0009000000001234ull;

uint32_t U32(const std::vector<uint8_t>& b, size_t at) {
	uint32_t v;
	std::memcpy(&v, &b[at], 4);
	return v;
}
uint64_t U64(const std::vector<uint8_t>& b, size_t at) {
	uint64_t v;
	std::memcpy(&v, &b[at], 8);
	return v;
}

FIND_USER_INFO Ask(uint64_t xuid, const char* name = "") {
	FIND_USER_INFO r{};
	r.qwUserId = xuid;
	strncpy_s(r.szGamerTag, name, _TRUNCATE);
	return r;
}

// The layout alone (AnswerFindUsers), with a fixed directory.
void ReplyLayoutByteForByte() {
	const auto nameOf = [](uint64_t x) -> std::optional<std::string> {
		if (x == kSelf) return std::string("FRaccie");
		if (x == kOther) return std::string("ExactlyFifteen!");
		return std::nullopt;
	};
	const auto xuidOf = [](const std::string& n) -> std::optional<uint64_t> {
		return n == "FRaccie" ? std::optional<uint64_t>(kSelf) : std::nullopt;
	};
	const FIND_USER_INFO asks[4] = {Ask(kOther), Ask(kUnknown), Ask(0, "FRaccie"), Ask(kSelf)};
	std::vector<uint8_t> buf(8 + 24 * 4, 0xCC);
	auto* resp = reinterpret_cast<FIND_USERS_RESPONSE*>(buf.data());
	CHECK_EQ(AnswerFindUsers(4, asks, static_cast<DWORD>(buf.size()), resp, nameOf, xuidOf), DWORD{ERROR_SUCCESS});
	CHECK_EQ(U32(buf, 0), 3u);                                                       // count at +0
	CHECK_EQ(U32(buf, 4), static_cast<uint32_t>(reinterpret_cast<uintptr_t>(buf.data() + 8)));   // entries right after
	const char* names[3] = {"ExactlyFifteen!", "FRaccie", "FRaccie"};
	const uint64_t xuids[3] = {kOther, kSelf, kSelf};   // the unknown one is left out, the order kept
	for (size_t i = 0; i < 3; ++i) {
		const size_t e = 8 + 24 * i;
		CHECK_EQ(U64(buf, e), xuids[i]);
		CHECK_EQ(std::string(reinterpret_cast<const char*>(&buf[e + 8])), std::string(names[i]));
		const size_t len = std::strlen(names[i]);
		for (size_t j = len; j < 16; ++j) CHECK_EQ(buf[e + 8 + j], uint8_t{0});   // NUL-padded, 15 + NUL fits
	}
	for (size_t i = 8 + 24 * 3; i < buf.size(); ++i) CHECK_EQ(buf[i], uint8_t{0});   // the unused entry is zero
	// Too small for the entries asked: refused, nothing written.
	std::vector<uint8_t> small(8 + 24 * 3, 0xCC);
	CHECK_EQ(AnswerFindUsers(4, asks, static_cast<DWORD>(small.size()), reinterpret_cast<FIND_USERS_RESPONSE*>(small.data()),
		nameOf, xuidOf), DWORD{ERROR_INSUFFICIENT_BUFFER});
	CHECK_EQ(small[0], uint8_t{0xCC});
}

void BookKeepsAndCaps() {
	NameBook book;
	CHECK(book.Note(kOther, "sokiee", 100));
	CHECK(!book.Note(kOther, "sokiee", 200));   // seen again: no rewrite
	CHECK(book.Note(kOther, "sokiee2", 300));   // renamed (SFXT_XUID keeps the XUID): the latest name
	CHECK(!book.Note(0, "zero", 1));
	CHECK(!book.Note(kOld, "", 1));
	CHECK(!book.Note(kOld, "tab\there", 1));
	CHECK(!book.Note(kOld, "SixteenCharsLong", 1));
	CHECK_EQ(book.Find(kOther).value_or(""), std::string("sokiee2"));
	CHECK_EQ(book.FindByName("SOKIEE2").value_or(0), kOther);
	CHECK(!book.Find(kUnknown));
	CHECK_EQ(book.Text(), std::string("00094863d285942d\tsokiee2\t300\n"));

	NameBook copy;
	copy.Parse(book.Text() + "garbage line\n0009\tshort\t1\r\n0009000000000bad\tOld One\t50\r\n");
	CHECK_EQ(copy.Size(), size_t{2});
	CHECK_EQ(copy.Find(kOld).value_or(""), std::string("Old One"));

	NameBook full;
	for (uint64_t i = 1; i <= kNameBookCap + 5; ++i) full.Note(0x0009000000000000ull + i, "p" + std::to_string(i), static_cast<int64_t>(i));
	CHECK_EQ(full.Size(), kNameBookCap);
	CHECK(!full.Find(0x0009000000000001ull));   // the oldest went first
	CHECK(full.Find(0x0009000000000000ull + kNameBookCap + 5));
}

void BookFileSurvivesARestart() {
	wchar_t dir[MAX_PATH];
	GetTempPathW(MAX_PATH, dir);
	const std::wstring path = std::wstring(dir) + L"sfxt-names-test-" + std::to_wstring(GetCurrentProcessId()) + L".tsv";
	DeleteFileW(path.c_str());
	{
		NameBook book;
		book.Open(path);   // no file yet: empty
		CHECK_EQ(book.Size(), size_t{0});
		book.Note(kOther, "sokiee", 1234);
	}
	NameBook again;
	again.Open(path);
	CHECK_EQ(again.Find(kOther).value_or(""), std::string("sokiee"));
	CHECK(GetFileAttributesW((path + L".tmp").c_str()) == INVALID_FILE_ATTRIBUTES);   // replaced, not left behind
	DeleteFileW(path.c_str());
}

// The ordinal on a room: self, a member that is up, the same after it left, the book for one from an earlier room,
// a miss; with an overlapped, 997 and the result in it.
void OrdinalAnswersFromTheRoom() {
	FakeHub hub;
	Peer me(hub, kSelf, "FRaccie");
	auto other = std::make_unique<Peer>(hub, kOther, "sokiee");
	me.Start();
	other->Start();
	hub.Pump();
	me.context.sessions->names().Note(kOld, "Old One", 1);   // met in an earlier room (the book's file at boot)
	other.reset();   // sokiee leaves the room
	hub.Pump();
	CHECK_EQ(me.context.sessions->names().Find(kOther).value_or(""), std::string("sokiee"));

	me.On([&] {
		const FIND_USER_INFO asks[5] = {Ask(kSelf), Ask(kOther), Ask(kOld), Ask(kUnknown), Ask(0, "sokiee")};
		std::vector<uint8_t> buf(8 + 24 * 5, 0xCC);
		auto* resp = reinterpret_cast<FIND_USERS_RESPONSE*>(buf.data());
		XOVERLAPPED ov{};
		ov.InternalLow = 0xDEAD;
		CHECK_EQ(api::XUserFindUsers(kSelf, 5, asks, static_cast<DWORD>(buf.size()), resp, &ov), DWORD{997});
		CHECK_EQ(static_cast<DWORD>(ov.InternalLow), DWORD{ERROR_SUCCESS});   // done: the poll reads it at once
		DWORD result = 0xFFFFFFFF;
		CHECK_EQ(api::XGetOverlappedResult(&ov, &result, FALSE), DWORD{ERROR_SUCCESS});
		CHECK_EQ(resp->dwResults, 4u);
		CHECK_EQ(std::string(resp->pUsers[0].szGamerTag), std::string("FRaccie"));
		CHECK_EQ(std::string(resp->pUsers[1].szGamerTag), std::string("sokiee"));
		CHECK_EQ(std::string(resp->pUsers[2].szGamerTag), std::string("Old One"));
		CHECK_EQ(resp->pUsers[3].qwUserId, kOther);   // by gamertag
		// Without an overlapped the result is the return value; a short buffer is refused either way.
		CHECK_EQ(api::XUserFindUsers(kSelf, 1, asks, 8 + 24, resp, nullptr), DWORD{ERROR_SUCCESS});
		CHECK_EQ(api::XUserFindUsers(kSelf, 2, asks, 8 + 24, resp, nullptr), DWORD{ERROR_INSUFFICIENT_BUFFER});
		return 0;
	});
	CHECK(me.HasLine("XUserFindUsers count 5 -> found 4, 997"));
}

} // namespace

int main() {
	ReplyLayoutByteForByte();
	BookKeepsAndCaps();
	BookFileSurvivesARestart();
	OrdinalAnswersFromTheRoom();
	std::puts("SfxtXliveNames: ok");
	return 0;
}
