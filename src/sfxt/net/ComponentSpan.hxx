// One component's memento inside a fighter's memento (Sfxt.hxx FighterComponentRange): the memento's start table holds
// n absolute addresses (0: the fighter lacks that component), components lie one after the other and the last runs to
// the memento's end. Header-only, no Windows or game includes.
#pragma once

#include <cstdint>

namespace sfxt::net {

// [begin, end) of component k in memento bytes (base: the memento's address, size: its bytes); false when entry k is 0
// or out of order.
inline bool ComponentSpan(const uint32_t* table, int n, int k, uint32_t base, uint32_t size, uint32_t& begin, uint32_t& end) {
	if (k < 0 || k >= n || !table[k] || table[k] < base || table[k] - base > size) return false;
	uint32_t next = base + size;
	for (int i = k + 1; i < n; ++i) // the next component the fighter has
		if (table[i]) {
			next = table[i];
			break;
		}
	if (next < table[k] || next - base > size) return false;
	begin = table[k] - base;
	end = next - base;
	return true;
}

} // namespace sfxt::net
