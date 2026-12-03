#pragma once

// A fake XG::Eva::EmEffect manager and its three pools, laid out byte for byte as the game's (design 1.1) in a buffer
// that stands for a window of the 32-bit address space, with the game's alloc, free, live-list and seed rules. The
// tests run EffectState against it through the same GameMemory the game uses.

#include <doctest/doctest.h>

#include "game/BattleAddresses.hxx"
#include "game/battle/EffectState.hxx"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <variant>
#include <vector>

namespace sfxt::game::test {

// The two builds' effect addresses as the game has them at its preferred base (BattleAddresses.inc).
inline EffectBuild BuildAt(ExeBuild build, std::intptr_t imageDelta = 0) {
	return EffectBuildFor(*BattleAddressesFor(build), reinterpret_cast<const void*>(kPreferredBase + static_cast<std::uintptr_t>(imageDelta)));
}
inline const EffectBuild kSteamEffectBuild = BuildAt(ExeBuild::Steam);
inline const EffectBuild kCommunityEffectBuild = BuildAt(ExeBuild::Community);

// The manager's pools, in its order (eva::kPoolSpecs).
enum class Pool : std::size_t { Effects, Nodes, Elements };

class FakeEva {
public:
	explicit FakeEva(const EffectBuild& build = kSteamEffectBuild)
	    : manager_(build.evaManager), base_(build.evaManager & ~GameAddress{0xFFF}), window_(kWindowSize) {
		Store(manager_ + eva::kVftable, build.evaManagerVftable);
		GameAddress next = (manager_ + 0x100 + 0xF) & ~GameAddress{0xF};
		for (std::size_t i = 0; i < eva::kPoolCount; ++i) {
			const eva::PoolSpec spec = eva::kPoolSpecs[i];
			Store(manager_ + eva::kPoolCounts + 4 * static_cast<GameAddress>(i), spec.capacity);
			eva::PoolHeader header{next, next, next + spec.capacity * spec.entrySize, spec.capacity, 0, 0};
			for (std::uint32_t slot = 0; slot < spec.capacity; ++slot)
				Store(header.freeStack + 4 * slot, header.elements + slot * spec.entrySize);
			Store(HeaderAt(static_cast<Pool>(i)), header);
			next = (header.freeStack + 4 * spec.capacity + 0xF) & ~GameAddress{0xF};
		}
		const GameAddress list = manager_ + eva::kLiveList;
		Store(list, eva::ListHeader{list, list, 0});
		Store(manager_ + eva::kSeed, std::uint32_t{0x1234});
	}

	GameMemory Memory() const { return {reinterpret_cast<std::uintptr_t>(window_.data()) - base_}; }
	GameAddress Manager() const { return manager_; }
	GameAddress HeaderAt(Pool pool) const { return eva::HeaderAt(manager_, static_cast<std::size_t>(pool)); }
	eva::PoolHeader Header(Pool pool) const { return Load<eva::PoolHeader>(HeaderAt(pool)); }

	// EmEffect's pool alloc: pops freeStack[used++], 0 when full.
	GameAddress Alloc(Pool pool) {
		eva::PoolHeader header = Header(pool);
		if (header.used == header.capacity) return 0;
		const GameAddress slot = Load<GameAddress>(header.freeStack + 4 * header.used);
		++header.used;
		if (header.peak < header.used) header.peak = header.used;
		Store(HeaderAt(pool), header);
		return slot;
	}
	// The pool free: freeStack[--used] = slot.
	void Free(Pool pool, GameAddress slot) {
		eva::PoolHeader header = Header(pool);
		--header.used;
		Store(header.freeStack + 4 * header.used, slot);
		Store(HeaderAt(pool), header);
	}

	// An EmEffectEcb's link (+0x04 next, +0x08 prev) at the live list's tail, as EmEffect::vf5 inserts it.
	void Link(GameAddress ecb) {
		const GameAddress list = manager_ + eva::kLiveList;
		auto header = Load<eva::ListHeader>(list);
		const GameAddress link = ecb + 4, tail = header.prev;
		Store(link, list);
		Store(link + 4, tail);
		Store(tail, link); // the old tail's next, or the sentinel's when the list was empty
		header.prev = link;
		if (tail == list) header.next = link;
		++header.count;
		Store(list, header);
	}
	void Unlink(GameAddress ecb) {
		const GameAddress list = manager_ + eva::kLiveList, link = ecb + 4;
		const auto next = Load<GameAddress>(link), prev = Load<GameAddress>(link + 4);
		Store(prev, next);     // prev's next (prev is a link or the sentinel, both with next first)
		Store(next + 4, prev); // next's prev
		auto header = Load<eva::ListHeader>(list);
		--header.count;
		Store(list + offsetof(eva::ListHeader, count), header.count);
	}

	// Eva::EmRandom's step on the manager's seed (what EmEffect::vf5 draws for each new effect).
	std::uint32_t DrawSeed() {
		const auto seed = Load<std::uint32_t>(manager_ + eva::kSeed) * 0x19660Du + 0x3C6EF35Fu;
		Store(manager_ + eva::kSeed, seed);
		return seed;
	}

	void Fill(GameAddress at, std::size_t size, std::uint8_t value) { std::memset(Host(at), value, size); }
	std::vector<std::byte> Bytes(GameAddress at, std::size_t size) const {
		return {Host(at), Host(at) + size};
	}
	const std::vector<std::byte>& Window() const { return window_; }

	template <class T> T Load(GameAddress at) const { return Memory().Load<T>(at); }
	template <class T> void Store(GameAddress at, const T& value) { Memory().Store(at, value); }

private:
	static constexpr std::size_t kWindowSize = 0xC0000;
	std::byte* Host(GameAddress at) { return window_.data() + (at - base_); }
	const std::byte* Host(GameAddress at) const { return window_.data() + (at - base_); }

	GameAddress manager_;
	GameAddress base_;
	std::vector<std::byte> window_;
};

// Where `now` differs from `expected` in what a restore must reproduce: each pool's counts and whole free stack, the
// bytes of every slot live in `expected`, the live-list header and the seed. Empty when they agree. Free slots are not
// compared: Restore leaves them as they are (design 8.e).
inline std::string LiveDifference(const FakeEva& now, const FakeEva& expected) {
	for (std::size_t i = 0; i < eva::kPoolCount; ++i) {
		const auto pool = static_cast<Pool>(i);
		const eva::PoolSpec spec = eva::kPoolSpecs[i];
		const eva::PoolHeader want = expected.Header(pool), got = now.Header(pool);
		const std::string name = "pool " + std::to_string(i);
		if (want.used != got.used || want.peak != got.peak) return name + ": counts";
		if (now.Bytes(want.freeStack, 4 * spec.capacity) != expected.Bytes(want.freeStack, 4 * spec.capacity))
			return name + ": free stack";
		std::vector<bool> free(spec.capacity);
		for (std::uint32_t k = want.used; k < spec.capacity; ++k)
			free[(expected.Load<GameAddress>(want.freeStack + 4 * k) - want.elements) / spec.entrySize] = true;
		for (std::uint32_t slot = 0; slot < spec.capacity; ++slot) {
			const GameAddress at = want.elements + slot * spec.entrySize;
			if (!free[slot] && now.Bytes(at, spec.entrySize) != expected.Bytes(at, spec.entrySize))
				return name + ": live slot " + std::to_string(slot);
		}
	}
	const GameAddress list = expected.Manager() + eva::kLiveList, seed = expected.Manager() + eva::kSeed;
	if (now.Bytes(list, sizeof(eva::ListHeader)) != expected.Bytes(list, sizeof(eva::ListHeader))) return "live list";
	if (now.Bytes(seed, 4) != expected.Bytes(seed, 4)) return "seed";
	return "";
}

// EffectState::Open on the fake, which must succeed.
inline EffectState Opened(const FakeEva& fake, const EffectBuild& build = kSteamEffectBuild) {
	auto opened = EffectState::Open(fake.Memory(), build);
	REQUIRE(std::holds_alternative<EffectState>(opened));
	return std::get<EffectState>(std::move(opened));
}

} // namespace sfxt::game::test
