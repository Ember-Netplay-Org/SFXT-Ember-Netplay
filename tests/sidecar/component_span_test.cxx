// A fighter memento's component spans (net/ComponentSpan.hxx), no game.
#include <cstdio>

#include "net/ComponentSpan.hxx"
#include "test_support.hxx"

using namespace sfxt::net;

namespace {

// A fighter memento's component table: spans run to the next present component, the last to the memento's end, and a
// missing or misplaced entry gives none.
void ComponentSpans() {
	const uint32_t base = 0x1000, size = 0x28E0;
	uint32_t table[6] = {base + 0x1C10, base + 0x21C0, base + 0x25B0, base + 0x2610, base + 0x2640, base + 0x28D0};
	uint32_t b = 0, e = 0;
	CHECK(ComponentSpan(table, 6, 1, base, size, b, e));
	CHECK_EQ(b, 0x21C0u);
	CHECK_EQ(e, 0x25B0u);
	CHECK(ComponentSpan(table, 6, 5, base, size, b, e));
	CHECK_EQ(e, size);
	table[2] = 0; // the fighter lacks component 2: component 1 runs to component 3
	CHECK(ComponentSpan(table, 6, 1, base, size, b, e));
	CHECK_EQ(e, 0x2610u);
	CHECK(!ComponentSpan(table, 6, 2, base, size, b, e));
	CHECK(!ComponentSpan(table, 6, 6, base, size, b, e));
	CHECK(!ComponentSpan(table, 6, -1, base, size, b, e));
	table[3] = base + 0x2000; // out of order
	CHECK(!ComponentSpan(table, 6, 1, base, size, b, e));
	table[3] = base + 0x2610;
	table[1] = base + size + 4; // past the memento
	CHECK(!ComponentSpan(table, 6, 1, base, size, b, e));
	table[1] = base - 4; // before it
	CHECK(!ComponentSpan(table, 6, 1, base, size, b, e));
}

} // namespace

int main() {
	ComponentSpans();
	std::puts("Component spans passed");
	return 0;
}
