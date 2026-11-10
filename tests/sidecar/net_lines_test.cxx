// The I8 line protocol: each line formats exactly as the spec writes it, parses back to the same fields, and anything
// malformed (or another kind of room line) parses to monostate rather than to a wrong value.
#include "net/NetLines.hxx"
#include "test_support.hxx"

#include <string>
#include <variant>

using namespace sfxt::net;

namespace {

template <typename T>
T Parsed(const std::string& text) {
	const NetLine line = ParseLine(text);
	if (!std::holds_alternative<T>(line)) {
		std::fprintf(stderr, "'%s' did not parse to the expected kind\n", text.c_str());
		std::exit(1);
	}
	return std::get<T>(line);
}

void Rejected(const char* text) {
	if (!std::holds_alternative<std::monostate>(ParseLine(text))) {
		std::fprintf(stderr, "'%s' should not parse\n", text);
		std::exit(1);
	}
}

void FormatsAsTheSpec() {
	CHECK_EQ(FormatLine(BattleSlotsLine{3, 0x5}), std::string("bslots 3 5"));
	CHECK_EQ(FormatLine(BattleSlotsLine{0, 0}), std::string("bslots 0 0"));
	CHECK_EQ(FormatLine(BattleSlotsLine{12, 0xc}), std::string("bslots 12 c"));
	CHECK_EQ(FormatLine(BattleEndLine{7}), std::string("bend 7"));
	CHECK_EQ(FormatLine(SumLine{{2, 41}, 360, 0x00ab12ef}), std::string("sum 2.41 360 00ab12ef"));
	CHECK_EQ(FormatSumKey({5, 4294967295u}), std::string("5.4294967295"));
	CHECK_EQ(FormatLine(BattleDoneLine{{0, 3}, 5084}), std::string("bdone 0.3 5084"));
	CHECK_EQ(FormatLine(BattleCancelLine{4, CancelReason::SessionFailed}), std::string("bcancel 4 session"));
	CHECK_EQ(FormatLine(BattleCancelLine{1, CancelReason::MemberMissing}), std::string("bcancel 1 member"));
}

void RoundTrips() {
	for (const BattleSlotsLine& l : {BattleSlotsLine{0, 0}, BattleSlotsLine{1, 1}, BattleSlotsLine{4294967295u, 0xf}})
		CHECK(Parsed<BattleSlotsLine>(FormatLine(l)) == l);
	CHECK(Parsed<BattleEndLine>(FormatLine(BattleEndLine{99})) == BattleEndLine{99});
	const SumLine sum{{0, 1}, 10, 0xffffffffu};
	CHECK(Parsed<SumLine>(FormatLine(sum)) == sum);
	const BattleDoneLine done{{5, 4294967295u}, 4294967295u};
	CHECK(Parsed<BattleDoneLine>(FormatLine(done)) == done);
	for (CancelReason why : kCancelReasons) {
		const BattleCancelLine cancel{4294967295u, why};
		CHECK(Parsed<BattleCancelLine>(FormatLine(cancel)) == cancel);
	}
}

void AcceptsAPrefixedMask() {
	CHECK(Parsed<BattleSlotsLine>("bslots 2 0x3") == (BattleSlotsLine{2, 3}));
	CHECK(Parsed<BattleSlotsLine>("bslots 2 0XA") == (BattleSlotsLine{2, 0xA}));
}

void RejectsMalformed() {
	Rejected("");
	Rejected("bslots");
	Rejected("bslots 1");
	Rejected("bslots 1 3 extra");
	Rejected("bslots -1 3");
	Rejected("bslots +1 3");
	Rejected("bslots 1 g");
	Rejected("bslots 1 0x");
	Rejected("bslots 1 123456789");     // more than 8 hex digits
	Rejected("bslots 4294967296 1");    // battle counter overflow
	Rejected("bslots  1 3");            // a double space
	Rejected("bslots 1 3 ");            // a trailing space
	Rejected("bend");
	Rejected("bend x");
	Rejected("bend 1 2");
	Rejected("sum 1 2 3");              // no key dot
	Rejected("sum 6.1 2 3");            // seat out of range
	Rejected("sum .1 2 3");
	Rejected("sum 1. 2 3");
	Rejected("sum 1.1 2");
	Rejected("sum 1.1 2 0x3");          // the checksum has no prefix
	Rejected("sum 1.1 2 123456789");
	Rejected("bdone");
	Rejected("bdone 1.1");
	Rejected("bdone 1 2");               // no key dot
	Rejected("bdone 6.1 2");             // seat out of range
	Rejected("bdone 1.1 2 3");
	Rejected("bdone 1.1 -2");
	Rejected("bdone 1.1 2 ");
	Rejected("bcancel");
	Rejected("bcancel 1");
	Rejected("bcancel 1 why");          // not a reason token
	Rejected("bcancel x plan");
	Rejected("bcancel 1 plan extra");
	Rejected("bcancel 1 plan ");
	Rejected("bcancel 1 Plan");
	Rejected("Bslots 1 3");
	Rejected("ping 123");               // the room's own lines share the channel
}

} // namespace

int main() {
	FormatsAsTheSpec();
	RoundTrips();
	AcceptsAPrefixedMask();
	RejectsMalformed();
	return 0;
}
