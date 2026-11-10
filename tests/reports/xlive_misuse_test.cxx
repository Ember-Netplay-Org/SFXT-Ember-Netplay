// SfxtXliveMisuse (package CR): xlive's misuse check (src/xlive/core/Crash.hxx). The invalid-argument results are
// misuse and nothing else is; the first of each export is logged and sunk once, a second is only counted.
#include "Crash.hxx"
#include "Log.hxx"
#include "test_support.hxx"

#include <string>
#include <vector>

namespace {

std::vector<std::string> g_sunk;
void Sink(const char* kind, const char* text) { g_sunk.push_back(std::string(kind) + "|" + text); }

} // namespace

int main() {
	using namespace xlive::crash;
	CHECK(IsMisuse(87));          // ERROR_INVALID_PARAMETER
	CHECK(IsMisuse(0x80070057));  // E_INVALIDARG
	CHECK(IsMisuse(0x80004003));  // E_POINTER
	CHECK(!IsMisuse(0));
	CHECK(!IsMisuse(6));          // ERROR_INVALID_HANDLE: a closed handle is answered so on purpose
	CHECK(!IsMisuse(997));        // ERROR_IO_PENDING
	CHECK(!IsMisuse(0x80070490)); // not found
	CHECK_EQ(MisuseText("XGetOverlappedResult", 1083, 87), std::string("XGetOverlappedResult (ordinal 1083) -> 0x00000057"));

	xlive::Log log;
	std::vector<std::string> lines;
	log.SetSink([&](const std::string& line) { lines.push_back(line); });
	Misuse misuse;
	CHECK(!misuse.Check(&log, "XUserGetXUID", 5261, 0)); // not a misuse: nothing logged, nothing sunk
	CHECK(lines.empty());
	CHECK(misuse.Check(&log, "XUserGetXUID", 5261, 87)); // before a sink: logged, kept from the sink
	CHECK_EQ(lines.size(), size_t{1});
	CHECK_EQ(lines[0], std::string("[0] xlive: misuse XUserGetXUID (ordinal 5261) -> 0x00000057"));
	CHECK(g_sunk.empty());
	misuse.SetSink(Sink);
	CHECK(misuse.Check(&log, "XUserGetXUID", 5261, 87)); // the same export again: counted only
	CHECK_EQ(lines.size(), size_t{1});
	CHECK(g_sunk.empty());
	CHECK(misuse.Check(nullptr, "XUserGetName", 5263, 0x80070057)); // another: sunk, and without a log
	CHECK_EQ(g_sunk.size(), size_t{1});
	CHECK_EQ(g_sunk[0], std::string("xlive misuse|XUserGetName (ordinal 5263) -> 0x80070057"));
	CHECK_EQ(misuse.Reported(), size_t{2});
	std::printf("xlive misuse: ok\n");
	return 0;
}
