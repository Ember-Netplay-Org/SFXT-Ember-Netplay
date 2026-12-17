#include "ember/SfxtSteam.hxx"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace {
using namespace sfxte::steam;

constexpr char kBridge[] = "https://sfxt-bridge.embernetplay.link";
constexpr char kOtherBridge[] = "https://other.example";

RoomSeed Seed(std::uint8_t byte) {
	RoomSeed seed{};
	seed.fill(byte);
	return seed;
}

// Implements the room key's platform boundary without HKCU or a process
// snapshot, so these tests never read the machine's real Steam state.
class FakeSource final : public RoomKeySource {
public:
	struct Client {
		std::uint32_t pid = 0;
		std::uint32_t account = 0;
	};

	std::vector<Client> clients;
	std::vector<bool> steamProcesses{true};
	std::vector<std::uint32_t> checkedPids;
	std::size_t activeReads = 0;
	std::size_t seedReads = 0;
	bool seedAvailable = true;
	RoomSeed seed = Seed(7);

	bool ActiveClient(std::uint32_t& pid, std::uint32_t& account) override {
		++activeReads;
		if (clients.empty()) return false;
		const Client& client = clients[std::min<std::size_t>(activeReads - 1, clients.size() - 1)];
		if (!client.pid || !client.account) return false;
		pid = client.pid;
		account = client.account;
		return true;
	}

	bool IsSteamProcess(std::uint32_t pid) override {
		checkedPids.push_back(pid);
		if (steamProcesses.empty()) return false;
		const std::size_t index = std::min<std::size_t>(checkedPids.size() - 1, steamProcesses.size() - 1);
		return steamProcesses[index];
	}

	bool LocalSeed(RoomSeed& value) override {
		++seedReads;
		if (!seedAvailable) return false;
		value = seed;
		return true;
	}
};

FakeSource SignedIn(std::uint32_t account = 42, std::uint32_t pid = 100) {
	FakeSource source;
	source.clients.push_back({pid, account});
	return source;
}

bool LowerHex(const std::string& text) {
	if (text.size() != 64) return false;
	for (const char c : text) {
		if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
	}
	return true;
}

TEST_CASE("The room key needs a live, signed-in Steam client") {
	SUBCASE("no ActiveProcess record gives no key and asks for no seed") {
		FakeSource source;
		CHECK(RoomKey(kBridge, source).empty());
		CHECK(source.activeReads == 1);
		CHECK(source.checkedPids.empty());
		CHECK(source.seedReads == 0);
	}
	SUBCASE("a zero process id or account is not signed in") {
		FakeSource noPid;
		noPid.clients = {{0, 42}};
		CHECK(RoomKey(kBridge, noPid).empty());
		CHECK(noPid.checkedPids.empty());
		CHECK(noPid.seedReads == 0);
		FakeSource noAccount;
		noAccount.clients = {{100, 0}};
		CHECK(RoomKey(kBridge, noAccount).empty());
		CHECK(noAccount.checkedPids.empty());
		CHECK(noAccount.seedReads == 0);
	}
	SUBCASE("a stale process id or another image gives no key") {
		FakeSource source = SignedIn();
		source.steamProcesses = {false};
		CHECK(RoomKey(kBridge, source).empty());
		CHECK(source.checkedPids == std::vector<std::uint32_t>{100});
		CHECK(source.activeReads == 1);
		CHECK(source.seedReads == 0);
	}
	SUBCASE("an empty bridge id asks for nothing") {
		FakeSource source = SignedIn();
		CHECK(RoomKey("", source).empty());
		CHECK(source.activeReads == 0);
		CHECK(source.checkedPids.empty());
		CHECK(source.seedReads == 0);
	}
}

TEST_CASE("A sign-out, account switch or Steam exit at the recheck gives no key") {
	SUBCASE("sign-out at the recheck") {
		FakeSource source;
		source.clients = {{100, 42}, {100, 0}};
		CHECK(RoomKey(kBridge, source).empty());
		CHECK(source.activeReads == 2);
		CHECK(source.checkedPids == std::vector<std::uint32_t>{100});
		CHECK(source.seedReads == 0);
	}
	SUBCASE("another account at the recheck") {
		FakeSource source;
		source.clients = {{100, 42}, {100, 43}};
		CHECK(RoomKey(kBridge, source).empty());
		CHECK(source.activeReads == 2);
		CHECK(source.checkedPids == std::vector<std::uint32_t>{100});
		CHECK(source.seedReads == 0);
	}
	SUBCASE("a restarted Steam process at the recheck") {
		FakeSource source;
		source.clients = {{100, 42}, {200, 42}};
		CHECK(RoomKey(kBridge, source).empty());
		CHECK(source.activeReads == 2);
		CHECK(source.checkedPids == std::vector<std::uint32_t>{100});
		CHECK(source.seedReads == 0);
	}
	SUBCASE("ActiveProcess gone at the recheck") {
		FakeSource source;
		source.clients = {{100, 42}, {0, 0}};
		CHECK(RoomKey(kBridge, source).empty());
		CHECK(source.activeReads == 2);
		CHECK(source.checkedPids == std::vector<std::uint32_t>{100});
		CHECK(source.seedReads == 0);
	}
	SUBCASE("Steam exits after the account recheck") {
		FakeSource source = SignedIn();
		source.steamProcesses = {true, false};
		CHECK(RoomKey(kBridge, source).empty());
		CHECK(source.activeReads == 2);
		CHECK(source.checkedPids == std::vector<std::uint32_t>({100, 100}));
		CHECK(source.seedReads == 0);
	}
}

TEST_CASE("A signed-in Steam client and local seed derive one opaque key") {
	FakeSource source = SignedIn();
	const std::string key = RoomKey(kBridge, source);
	CHECK(LowerHex(key));
	CHECK(key == "fdfc64976988e050c0dc900d77d94776fd203b702b7803d52f0ca00eee1f9f17");
	CHECK(key == DeriveRoomKey(kBridge, 42, Seed(7)));
	CHECK(source.activeReads == 2);
	CHECK(source.checkedPids == std::vector<std::uint32_t>({100, 100}));
	CHECK(source.seedReads == 1);
}

TEST_CASE("The room key is stable across fresh Ember IDs and Steam restarts") {
	// An Ember ID is deliberately not an input: recreating it changes no part
	// of the key. The Steam process id is not part of it either.
	FakeSource before;
	before.clients = {{100, 42}};
	FakeSource after;
	after.clients = {{200, 42}};
	const std::string key = RoomKey(kBridge, before);
	CHECK(key == RoomKey(kBridge, after));
	CHECK(key == DeriveRoomKey(kBridge, 42, Seed(7)));
}

TEST_CASE("Steam accounts, local seeds and bridges give distinct keys") {
	const std::string key = DeriveRoomKey(kBridge, 42, Seed(7));
	FakeSource otherAccount = SignedIn(43);
	CHECK(LowerHex(RoomKey(kBridge, otherAccount)));
	CHECK(RoomKey(kBridge, otherAccount) != key);
	FakeSource otherSeed = SignedIn(42);
	otherSeed.seed = Seed(8);
	CHECK(LowerHex(RoomKey(kBridge, otherSeed)));
	CHECK(RoomKey(kBridge, otherSeed) != key);
	FakeSource otherBridge = SignedIn(42);
	CHECK(LowerHex(RoomKey(kOtherBridge, otherBridge)));
	CHECK(RoomKey(kOtherBridge, otherBridge) != key);
}

TEST_CASE("An unavailable or malformed local seed fails closed") {
	FakeSource unavailable = SignedIn();
	unavailable.seedAvailable = false;
	CHECK(RoomKey(kBridge, unavailable).empty());
	CHECK(unavailable.seedReads == 1);
	FakeSource zeroSeed = SignedIn();
	zeroSeed.seed.fill(0);
	CHECK(RoomKey(kBridge, zeroSeed).empty());
	CHECK(zeroSeed.seedReads == 1);
	CHECK(DeriveRoomKey("", 42, Seed(7)).empty());
	CHECK(DeriveRoomKey(kBridge, 0, Seed(7)).empty());
	CHECK(DeriveRoomKey(kBridge, 42, RoomSeed{}).empty());
}

// In-memory SeedStore modeling HKCU key/value state and cross-process locking
// without touching the Windows registry.
class FakeSeedStore final : public SeedStore {
public:
	enum class State {
		NoKey,
		KeyWithoutValue,
		Valid,
		PresentZero,
		Corrupt,
		Unreadable,
	};

	State state = State::NoKey;
	RoomSeed stored{};
	RoomSeed generated = Seed(19);
	bool lockOk = true;
	bool generateOk = true;
	bool writeOk = true;
	std::function<void()> onLock;

	bool locked = false;
	std::size_t reads = 0;
	std::size_t readsWhileLocked = 0;
	std::size_t locks = 0;
	std::size_t unlocks = 0;
	std::size_t generates = 0;
	std::size_t writes = 0;
	bool generatedWhileLocked = false;
	bool wroteWhileLocked = false;

	SeedReadStatus Read(RoomSeed& seed) override {
		++reads;
		if (locked) ++readsWhileLocked;
		switch (state) {
		case State::NoKey:
		case State::KeyWithoutValue:
			return SeedReadStatus::Missing;
		case State::Valid:
			seed = stored;
			return SeedReadStatus::Present;
		case State::PresentZero:
			seed.fill(0);
			return SeedReadStatus::Present;
		case State::Corrupt:
			return SeedReadStatus::Corrupt;
		case State::Unreadable:
			return SeedReadStatus::Unreadable;
		}
		return SeedReadStatus::Unreadable;
	}

	bool Lock() override {
		++locks;
		if (!lockOk || locked) return false;
		locked = true;
		if (onLock) onLock();
		return true;
	}

	void Unlock() override {
		++unlocks;
		locked = false;
	}

	bool Generate(RoomSeed& seed) override {
		++generates;
		generatedWhileLocked = locked;
		if (!generateOk) return false;
		seed = generated;
		return true;
	}

	bool Write(const RoomSeed& seed) override {
		++writes;
		wroteWhileLocked = locked;
		if (!writeOk) return false;
		stored = seed;
		state = State::Valid;
		return true;
	}
};

class StoreBackedSource final : public RoomKeySource {
public:
	FakeSeedStore& store;
	std::uint32_t pid = 100;
	std::uint32_t account = 42;

	explicit StoreBackedSource(FakeSeedStore& target) : store(target) {}
	bool ActiveClient(std::uint32_t& outPid, std::uint32_t& outAccount) override {
		outPid = pid;
		outAccount = account;
		return true;
	}
	bool IsSteamProcess(std::uint32_t checkedPid) override { return checkedPid == pid; }
	bool LocalSeed(RoomSeed& seed) override { return ReadOrCreateSeed(store, seed); }
};

TEST_CASE("Local seed creation, interrupted recovery and steady-state reads") {
	SUBCASE("first creation serializes, rereads under lock and persists a fresh seed") {
		FakeSeedStore store;
		store.state = FakeSeedStore::State::NoKey;
		store.generated = Seed(23);
		RoomSeed seed{};
		CHECK(ReadOrCreateSeed(store, seed));
		CHECK(seed == Seed(23));
		CHECK(store.state == FakeSeedStore::State::Valid);
		CHECK(store.stored == Seed(23));
		CHECK(store.reads == 2);
		CHECK(store.readsWhileLocked == 1);
		CHECK(store.locks == 1);
		CHECK(store.unlocks == 1);
		CHECK(!store.locked);
		CHECK(store.generates == 1);
		CHECK(store.generatedWhileLocked);
		CHECK(store.writes == 1);
		CHECK(store.wroteWhileLocked);
	}
	SUBCASE("interrupted creation (key exists without value) recovers the missing seed") {
		FakeSeedStore store;
		store.state = FakeSeedStore::State::KeyWithoutValue;
		store.generated = Seed(31);
		RoomSeed recovered{};
		CHECK(ReadOrCreateSeed(store, recovered));
		CHECK(recovered == Seed(31));
		CHECK(store.state == FakeSeedStore::State::Valid);
		CHECK(store.stored == Seed(31));
		CHECK(store.reads == 2);
		CHECK(store.readsWhileLocked == 1);
		CHECK(store.locks == 1);
		CHECK(store.unlocks == 1);
		CHECK(!store.locked);
		CHECK(store.generates == 1);
		CHECK(store.writes == 1);

		RoomSeed reused{};
		CHECK(ReadOrCreateSeed(store, reused));
		CHECK(reused == Seed(31));
		CHECK(store.reads == 3);
		CHECK(store.locks == 1);
		CHECK(store.generates == 1);
		CHECK(store.writes == 1);
	}
	SUBCASE("recovered seed produces a stable opaque room key") {
		FakeSeedStore store;
		store.state = FakeSeedStore::State::KeyWithoutValue;
		store.generated = Seed(7);
		StoreBackedSource source(store);
		const std::string first = RoomKey(kBridge, source);
		const std::string second = RoomKey(kBridge, source);
		CHECK(LowerHex(first));
		CHECK(first == DeriveRoomKey(kBridge, 42, Seed(7)));
		CHECK(second == first);
		CHECK(store.writes == 1);
	}
	SUBCASE("existing valid seed stays unchanged on the lock-free fast path") {
		FakeSeedStore store;
		store.state = FakeSeedStore::State::Valid;
		store.stored = Seed(11);
		RoomSeed seed{};
		CHECK(ReadOrCreateSeed(store, seed));
		CHECK(seed == Seed(11));
		CHECK(store.stored == Seed(11));
		CHECK(store.reads == 1);
		CHECK(store.readsWhileLocked == 0);
		CHECK(store.locks == 0);
		CHECK(store.unlocks == 0);
		CHECK(store.generates == 0);
		CHECK(store.writes == 0);
	}
}

TEST_CASE("Corrupt, unreadable or failed seed states fail closed without overwriting") {
	SUBCASE("corrupt existing value is never overwritten") {
		FakeSeedStore store;
		store.state = FakeSeedStore::State::Corrupt;
		RoomSeed seed = Seed(99);
		CHECK_FALSE(ReadOrCreateSeed(store, seed));
		CHECK(seed == Seed(99));
		CHECK(store.state == FakeSeedStore::State::Corrupt);
		CHECK(store.reads == 1);
		CHECK(store.locks == 0);
		CHECK(store.generates == 0);
		CHECK(store.writes == 0);
	}
	SUBCASE("unreadable key or value is never overwritten") {
		FakeSeedStore store;
		store.state = FakeSeedStore::State::Unreadable;
		RoomSeed seed = Seed(99);
		CHECK_FALSE(ReadOrCreateSeed(store, seed));
		CHECK(seed == Seed(99));
		CHECK(store.state == FakeSeedStore::State::Unreadable);
		CHECK(store.reads == 1);
		CHECK(store.locks == 0);
		CHECK(store.generates == 0);
		CHECK(store.writes == 0);
	}
	SUBCASE("all-zero value reported as present fails closed without overwriting") {
		FakeSeedStore store;
		store.state = FakeSeedStore::State::PresentZero;
		RoomSeed seed = Seed(99);
		CHECK_FALSE(ReadOrCreateSeed(store, seed));
		CHECK(seed == Seed(99));
		CHECK(store.state == FakeSeedStore::State::PresentZero);
		CHECK(store.reads == 1);
		CHECK(store.locks == 0);
		CHECK(store.writes == 0);
	}
	SUBCASE("generator failure or all-zero generated seed unlocks without writing") {
		FakeSeedStore failedGen;
		failedGen.state = FakeSeedStore::State::KeyWithoutValue;
		failedGen.generateOk = false;
		RoomSeed seed = Seed(99);
		CHECK_FALSE(ReadOrCreateSeed(failedGen, seed));
		CHECK(seed == Seed(99));
		CHECK(failedGen.state == FakeSeedStore::State::KeyWithoutValue);
		CHECK(failedGen.locks == 1);
		CHECK(failedGen.unlocks == 1);
		CHECK(!failedGen.locked);
		CHECK(failedGen.writes == 0);

		FakeSeedStore zeroGen;
		zeroGen.state = FakeSeedStore::State::NoKey;
		zeroGen.generated.fill(0);
		CHECK_FALSE(ReadOrCreateSeed(zeroGen, seed));
		CHECK(seed == Seed(99));
		CHECK(zeroGen.state == FakeSeedStore::State::NoKey);
		CHECK(zeroGen.locks == 1);
		CHECK(zeroGen.unlocks == 1);
		CHECK(!zeroGen.locked);
		CHECK(zeroGen.writes == 0);
	}
	SUBCASE("write failure unlocks and does not expose the unwritten seed") {
		FakeSeedStore store;
		store.state = FakeSeedStore::State::KeyWithoutValue;
		store.generated = Seed(41);
		store.writeOk = false;
		RoomSeed seed = Seed(99);
		CHECK_FALSE(ReadOrCreateSeed(store, seed));
		CHECK(seed == Seed(99));
		CHECK(store.state == FakeSeedStore::State::KeyWithoutValue);
		CHECK(store.locks == 1);
		CHECK(store.unlocks == 1);
		CHECK(!store.locked);
		CHECK(store.writes == 1);
	}
}

TEST_CASE("Concurrent seed conflicts resolve via locked reread or bounded lock failure") {
	SUBCASE("peer creates the seed while waiting for the lock") {
		FakeSeedStore store;
		store.state = FakeSeedStore::State::NoKey;
		store.onLock = [&store]() {
			store.stored = Seed(55);
			store.state = FakeSeedStore::State::Valid;
		};
		RoomSeed seed{};
		CHECK(ReadOrCreateSeed(store, seed));
		CHECK(seed == Seed(55));
		CHECK(store.stored == Seed(55));
		CHECK(store.reads == 2);
		CHECK(store.readsWhileLocked == 1);
		CHECK(store.locks == 1);
		CHECK(store.unlocks == 1);
		CHECK(!store.locked);
		CHECK(store.generates == 0);
		CHECK(store.writes == 0);
	}
	SUBCASE("peer recovers an interrupted missing value while waiting for the lock") {
		FakeSeedStore store;
		store.state = FakeSeedStore::State::KeyWithoutValue;
		store.onLock = [&store]() {
			store.stored = Seed(66);
			store.state = FakeSeedStore::State::Valid;
		};
		RoomSeed seed{};
		CHECK(ReadOrCreateSeed(store, seed));
		CHECK(seed == Seed(66));
		CHECK(store.reads == 2);
		CHECK(store.readsWhileLocked == 1);
		CHECK(store.locks == 1);
		CHECK(store.unlocks == 1);
		CHECK(store.generates == 0);
		CHECK(store.writes == 0);
	}
	SUBCASE("value turning corrupt or unreadable before locked reread is never overwritten") {
		FakeSeedStore corruptLater;
		corruptLater.state = FakeSeedStore::State::KeyWithoutValue;
		corruptLater.onLock = [&corruptLater]() { corruptLater.state = FakeSeedStore::State::Corrupt; };
		RoomSeed seed = Seed(99);
		CHECK_FALSE(ReadOrCreateSeed(corruptLater, seed));
		CHECK(seed == Seed(99));
		CHECK(corruptLater.state == FakeSeedStore::State::Corrupt);
		CHECK(corruptLater.reads == 2);
		CHECK(corruptLater.locks == 1);
		CHECK(corruptLater.unlocks == 1);
		CHECK(corruptLater.generates == 0);
		CHECK(corruptLater.writes == 0);

		FakeSeedStore unreadableLater;
		unreadableLater.state = FakeSeedStore::State::NoKey;
		unreadableLater.onLock = [&unreadableLater]() { unreadableLater.state = FakeSeedStore::State::Unreadable; };
		CHECK_FALSE(ReadOrCreateSeed(unreadableLater, seed));
		CHECK(seed == Seed(99));
		CHECK(unreadableLater.state == FakeSeedStore::State::Unreadable);
		CHECK(unreadableLater.reads == 2);
		CHECK(unreadableLater.locks == 1);
		CHECK(unreadableLater.unlocks == 1);
		CHECK(unreadableLater.generates == 0);
		CHECK(unreadableLater.writes == 0);
	}
	SUBCASE("bounded lock timeout fails closed without rereading, generating or writing") {
		FakeSeedStore store;
		store.state = FakeSeedStore::State::KeyWithoutValue;
		store.lockOk = false;
		RoomSeed seed = Seed(99);
		CHECK_FALSE(ReadOrCreateSeed(store, seed));
		CHECK(seed == Seed(99));
		CHECK(store.state == FakeSeedStore::State::KeyWithoutValue);
		CHECK(store.reads == 1);
		CHECK(store.readsWhileLocked == 0);
		CHECK(store.locks == 1);
		CHECK(store.unlocks == 0);
		CHECK(!store.locked);
		CHECK(store.generates == 0);
		CHECK(store.writes == 0);
	}
}
} // namespace
