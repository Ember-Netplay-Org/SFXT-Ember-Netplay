#include "ember/SfxtSteam.hxx"

#include "common/CoordinationBytes.hxx"

#include <windows.h>
#include <bcrypt.h>
#include <tlhelp32.h>

#include <cstdint>
#include <limits>
#include <string>
#include <string_view>

namespace sfxte::steam {
namespace {

constexpr std::string_view kDomain = "sfxt";
// SFxT Ember's HKCU key. Creation and missing-value recovery serialize on a
// per-session named mutex and reread under the lock so concurrent starts share
// one seed and a crash after key creation is recoverable.
constexpr wchar_t kSeedKey[] = L"Software\\SFxT Ember\\SteamRoomSeed";
constexpr wchar_t kSeedValue[] = L"Seed";
constexpr wchar_t kSeedMutex[] = L"Local\\SfxtEmberSteamRoomSeed";
constexpr DWORD kSeedLockWaitMs = 200;
constexpr wchar_t kActiveProcessKey[] = L"Software\\Valve\\Steam\\ActiveProcess";
constexpr wchar_t kPidValue[] = L"pid";
constexpr wchar_t kActiveUserValue[] = L"ActiveUser";
constexpr wchar_t kSteamExe[] = L"steam.exe";

struct RegKey {
	HKEY handle = nullptr;
	RegKey() = default;
	RegKey(const RegKey&) = delete;
	RegKey& operator=(const RegKey&) = delete;
	~RegKey() { if (handle) RegCloseKey(handle); }
};

bool ReadDword(HKEY key, const wchar_t* name, std::uint32_t& value) {
	DWORD type = 0;
	DWORD size = sizeof(DWORD);
	DWORD data = 0;
	if (RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<LPBYTE>(&data), &size) != ERROR_SUCCESS) return false;
	if (type != REG_DWORD || size != static_cast<DWORD>(sizeof(DWORD)) || data == 0) return false;
	value = data;
	return true;
}

bool ReadActiveClient(std::uint32_t& pid, std::uint32_t& account) {
	RegKey key;
	if (RegOpenKeyExW(HKEY_CURRENT_USER, kActiveProcessKey, 0, KEY_QUERY_VALUE, &key.handle) != ERROR_SUCCESS) return false;
	std::uint32_t foundPid = 0;
	std::uint32_t foundAccount = 0;
	if (!ReadDword(key.handle, kPidValue, foundPid) || !ReadDword(key.handle, kActiveUserValue, foundAccount)) return false;
	pid = foundPid;
	account = foundAccount;
	return true;
}

bool RunningSteam(std::uint32_t pid) {
	const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
	if (snapshot == INVALID_HANDLE_VALUE) return false;
	PROCESSENTRY32W entry{};
	entry.dwSize = sizeof(entry);
	bool matches = false;
	for (BOOL found = Process32FirstW(snapshot, &entry); found; found = Process32NextW(snapshot, &entry)) {
		if (entry.th32ProcessID != pid) continue;
		matches = lstrcmpiW(entry.szExeFile, kSteamExe) == 0;
		break;
	}
	CloseHandle(snapshot);
	return matches;
}

bool ValidSeed(const RoomSeed& seed) {
	for (const std::uint8_t byte : seed) if (byte) return true;
	return false;
}

SeedReadStatus ReadRegistrySeed(RoomSeed& seed) {
	RegKey key;
	const LSTATUS opened = RegOpenKeyExW(HKEY_CURRENT_USER, kSeedKey, 0, KEY_QUERY_VALUE, &key.handle);
	if (opened == ERROR_FILE_NOT_FOUND) return SeedReadStatus::Missing;
	if (opened != ERROR_SUCCESS) return SeedReadStatus::Unreadable;

	DWORD type = 0;
	DWORD size = static_cast<DWORD>(seed.size());
	RoomSeed value{};
	const LSTATUS queried = RegQueryValueExW(key.handle, kSeedValue, nullptr, &type, value.data(), &size);
	if (queried == ERROR_FILE_NOT_FOUND) return SeedReadStatus::Missing;
	if (queried == ERROR_MORE_DATA) return SeedReadStatus::Corrupt;
	if (queried != ERROR_SUCCESS) return SeedReadStatus::Unreadable;
	if (type != REG_BINARY || size != static_cast<DWORD>(seed.size()) || !ValidSeed(value)) return SeedReadStatus::Corrupt;
	seed = value;
	return SeedReadStatus::Present;
}

bool RandomSeed(RoomSeed& seed) {
	RoomSeed value{};
	const NTSTATUS status = BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(value.data()), static_cast<ULONG>(value.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
	if (status < 0 || !ValidSeed(value)) return false;
	seed = value;
	return true;
}

bool WriteRegistrySeed(const RoomSeed& seed) {
	if (!ValidSeed(seed)) return false;
	RegKey key;
	const LSTATUS made = RegCreateKeyExW(HKEY_CURRENT_USER, kSeedKey, 0, nullptr, REG_OPTION_NON_VOLATILE,
		KEY_SET_VALUE, nullptr, &key.handle, nullptr);
	if (made != ERROR_SUCCESS) return false;
	return RegSetValueExW(key.handle, kSeedValue, 0, REG_BINARY, seed.data(), static_cast<DWORD>(seed.size())) == ERROR_SUCCESS;
}

struct SeedLockGuard {
	SeedStore& store;
	bool locked = false;
	explicit SeedLockGuard(SeedStore& target) : store(target), locked(target.Lock()) {}
	SeedLockGuard(const SeedLockGuard&) = delete;
	SeedLockGuard& operator=(const SeedLockGuard&) = delete;
	~SeedLockGuard() {
		if (locked) store.Unlock();
	}
};

SeedReadStatus ReadChecked(SeedStore& store, RoomSeed& seed) {
	RoomSeed candidate{};
	const SeedReadStatus status = store.Read(candidate);
	if (status != SeedReadStatus::Present) return status;
	if (!ValidSeed(candidate)) return SeedReadStatus::Corrupt;
	seed = candidate;
	return SeedReadStatus::Present;
}

class WindowsSeedStore final : public SeedStore {
public:
	WindowsSeedStore() = default;
	WindowsSeedStore(const WindowsSeedStore&) = delete;
	WindowsSeedStore& operator=(const WindowsSeedStore&) = delete;
	~WindowsSeedStore() override { ReleaseLock(); }

	SeedReadStatus Read(RoomSeed& seed) override { return ReadRegistrySeed(seed); }

	bool Lock() override {
		if (mutex_) return false;
		const HANDLE handle = CreateMutexW(nullptr, FALSE, kSeedMutex);
		if (!handle) return false;
		const DWORD waited = WaitForSingleObject(handle, kSeedLockWaitMs);
		if (waited != WAIT_OBJECT_0 && waited != WAIT_ABANDONED) {
			CloseHandle(handle);
			return false;
		}
		mutex_ = handle;
		return true;
	}

	void Unlock() override { ReleaseLock(); }
	bool Generate(RoomSeed& seed) override { return RandomSeed(seed); }
	bool Write(const RoomSeed& seed) override { return WriteRegistrySeed(seed); }

private:
	HANDLE mutex_ = nullptr;

	void ReleaseLock() {
		if (!mutex_) return;
		ReleaseMutex(mutex_);
		CloseHandle(mutex_);
		mutex_ = nullptr;
	}
};

void AppendDword(std::string& out, std::uint32_t value) {
	for (int shift = 24; shift >= 0; shift -= 8) out.push_back(static_cast<char>((value >> shift) & 0xffU));
}

class WindowsRoomKeySource final : public RoomKeySource {
public:
	bool ActiveClient(std::uint32_t& pid, std::uint32_t& account) override { return ReadActiveClient(pid, account); }
	bool IsSteamProcess(std::uint32_t pid) override { return RunningSteam(pid); }
	bool LocalSeed(RoomSeed& seed) override {
		WindowsSeedStore store;
		return ReadOrCreateSeed(store, seed);
	}
};

} // namespace

bool ReadOrCreateSeed(SeedStore& store, RoomSeed& seed) {
	const SeedReadStatus initial = ReadChecked(store, seed);
	if (initial != SeedReadStatus::Missing) return initial == SeedReadStatus::Present;

	SeedLockGuard lock(store);
	if (!lock.locked) return false;

	const SeedReadStatus underLock = ReadChecked(store, seed);
	if (underLock != SeedReadStatus::Missing) return underLock == SeedReadStatus::Present;

	RoomSeed fresh{};
	if (!store.Generate(fresh) || !ValidSeed(fresh)) return false;
	if (!store.Write(fresh)) return false;
	seed = fresh;
	return true;
}

std::string DeriveRoomKey(const std::string& bridgeId, std::uint32_t account, const RoomSeed& seed) {
	if (bridgeId.empty() || account == 0 || bridgeId.size() > (std::numeric_limits<std::uint32_t>::max)() || !ValidSeed(seed)) return {};
	std::string material;
	material.reserve(kDomain.size() + sizeof(std::uint32_t) + bridgeId.size() + sizeof(std::uint32_t) + seed.size());
	material.append(kDomain.data(), kDomain.size());
	AppendDword(material, static_cast<std::uint32_t>(bridgeId.size()));
	material.append(bridgeId);
	AppendDword(material, account);
	material.append(reinterpret_cast<const char*>(seed.data()), seed.size());
	return sf4e::coordination::Sha256(material);
}

std::string RoomKey(const std::string& bridgeId, RoomKeySource& source) {
	if (bridgeId.empty()) return {};
	std::uint32_t pid = 0;
	std::uint32_t account = 0;
	if (!source.ActiveClient(pid, account) || pid == 0 || account == 0) return {};
	if (!source.IsSteamProcess(pid)) return {};
	std::uint32_t laterPid = 0;
	std::uint32_t laterAccount = 0;
	if (!source.ActiveClient(laterPid, laterAccount) || laterPid != pid || laterAccount != account) return {};
	if (!source.IsSteamProcess(pid)) return {};
	RoomSeed seed{};
	if (!source.LocalSeed(seed)) return {};
	return DeriveRoomKey(bridgeId, account, seed);
}

std::string CurrentRoomKey(const std::string& bridgeId) {
	WindowsRoomKeySource source;
	return RoomKey(bridgeId, source);
}

} // namespace sfxte::steam
