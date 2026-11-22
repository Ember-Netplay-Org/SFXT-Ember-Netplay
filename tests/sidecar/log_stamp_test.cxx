// sfxt.log's wall clock (LogStamp.hxx): a stamp line before the first line, then at most one a second.
#include "LogStamp.hxx"
#include "test_support.hxx"

#include <string>

using namespace sfxt;

int main() {
	CHECK(logstamp::Due(5, 0));
	CHECK(!logstamp::Due(1999, 1000));
	CHECK(logstamp::Due(2000, 1000));
	CHECK(logstamp::Due(90000, 1000));
	CHECK_EQ(logstamp::Line(2026, 11, 20, 9, 4, 5, 7), std::string("time: 2026-11-20 09:04:05.007 UTC\r\n"));
	// Not one of the verdict's anchored lines (Verdict.psm1 matches `^e2e: `, `^net: `, `^online: `, ...).
	CHECK(logstamp::Line(2026, 1, 1, 0, 0, 0, 0).rfind("time: ", 0) == 0);
	std::puts("SfxtLogStamp: all passed");
	return 0;
}
