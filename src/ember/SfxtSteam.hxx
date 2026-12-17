#pragma once

// The local Steam client's signed-in account as an optional public-room
// continuity hint. It is not a verified Steam identity or proof that the
// account owns anything. No Steam runtime or ticket is involved.
#include <array>
#include <cstdint>
#include <string>

namespace sfxte::steam {

// 32 random bytes kept for this Windows user under
// HKCU\Software\SFxT Ember. Never shown, logged or sent.
using RoomSeed = std::array<std::uint8_t, 32>;

enum class SeedReadStatus {
	Present,
	Missing,
	Corrupt,
	Unreadable,
};

// The storage and cross-process lock boundary for the persisted local seed.
// Production backs it with HKCU, a per-session named mutex and BCryptGenRandom.
// Tests implement it in memory and never touch the registry.
class SeedStore {
public:
	virtual ~SeedStore() = default;
	// Reads the persisted seed without modifying storage. Present populates
	// seed; Missing means the key or value is absent; Corrupt and Unreadable
	// must never be overwritten.
	virtual SeedReadStatus Read(RoomSeed& seed) = 0;
	// Acquires the cross-process creation lock with a bounded wait. False on
	// timeout or error.
	virtual bool Lock() = 0;
	// Releases a lock previously acquired by Lock().
	virtual void Unlock() = 0;
	// Produces 32 random bytes for a new seed.
	virtual bool Generate(RoomSeed& seed) = 0;
	// Persists a newly created seed, creating the key when needed. Called only
	// while the lock is held and Read() confirmed Missing.
	virtual bool Write(const RoomSeed& seed) = 0;
};

// Reads the persisted local seed, or creates/recovers it under the store's
// cross-process lock when the key or value is missing. Never overwrites a
// corrupt or unreadable existing value.
bool ReadOrCreateSeed(SeedStore& store, RoomSeed& seed);

// The platform reads a room key needs. Production (CurrentRoomKey) reads the
// Steam client's HKCU record, its process entry and the persisted seed. Tests
// implement this interface and never touch HKCU or the process list.
class RoomKeySource {
public:
	virtual ~RoomKeySource() = default;
	// The active Steam client's process id and account id; false when the
	// record is absent or not two non-zero DWORDs.
	virtual bool ActiveClient(std::uint32_t& pid, std::uint32_t& account) = 0;
	// True only while pid names a running Steam.exe process.
	virtual bool IsSteamProcess(std::uint32_t pid) = 0;
	// The persisted local seed, created on first use. False when the value is
	// missing, malformed or cannot be created.
	virtual bool LocalSeed(RoomSeed& seed) = 0;
};

// An opaque 64-character lower-case hex key scoped to bridgeId, or empty when
// no valid signed-in Steam client or local seed is available. The raw account
// id, seed and derived key must never be logged.
std::string RoomKey(const std::string& bridgeId, RoomKeySource& source);
std::string CurrentRoomKey(const std::string& bridgeId);

// The derivation alone: the domain "sfxt", bridgeId, account and the local
// seed. Empty for an empty bridge id or all-zero account/seed.
std::string DeriveRoomKey(const std::string& bridgeId, std::uint32_t account, const RoomSeed& seed);

} // namespace sfxte::steam
