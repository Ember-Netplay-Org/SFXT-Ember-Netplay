// Save compatibility under Ember's own protected data (package COMPAT, SAVES.md §1a-§1b). Every save file the game
// writes (save.dat, LIST and the 600 slot files) is an envelope: [u32 size][size bytes][4 protected bytes], the
// protected bytes being the data's CRC-32 through XLiveProtectData. This test runs the game's own two routines on Ember's
// ordinals, call for call as Hex-Rays shows them (Community fc1d9604, fix11.i64):
//   C 0x5CBDE0 (write): a context, the CRC (C 0x768FA0, the zlib CRC-32), the protected size, the protected bytes;
//   C 0x5CBEE0 (read): the size must come back 4, the bytes must equal the CRC, and the context's flag 1 together with
//   a nonzero online XUID rejects the file (Ember's online XUID is nonzero, so its flags must stay 0).
// Checked:
//   - a made-up envelope round-trips, a wrong CRC or a protected tail of another size is refused;
//   - the save folder of a new profile is 1000100010001000 (XUserGetSigninInfo's offline XUID), as under the stub;
//   - the e2e seed save (a test instance's first start, made with the stub; SFXT_SAVE_SEED or the DEV path), copied to
//     a temp folder first: every one of its files loads, and writing its data again gives the same bytes, file for
//     file (so a save Ember writes is one the stub would load and the other way round). The original is never written
//     and is checked unchanged. Without the seed that part is skipped with a note;
//   - the launcher's carry-over of a save made under XLiveLessNess (FirstStart.hxx): the newest folder is copied, every
//     file, the original kept, an existing offline save never replaced; the copied seed still loads.
#include "Api.hxx"
#include "FirstStart.hxx"
#include "test_support.hxx"

#include <windows.h>
#include <share.h>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <vector>

using namespace xlive;
namespace fs = std::filesystem;

namespace {

using Bytes = std::vector<BYTE>;

uint32_t Crc32(const BYTE* data, size_t size) {
	uint32_t crc = 0xFFFFFFFFu;
	for (size_t i = 0; i < size; ++i) {
		crc ^= data[i];
		for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1)));
	}
	return ~crc;
}

// C 0x5CBDE0: the envelope of `data`, or nothing when the protect fails.
std::optional<Bytes> WriteEnvelope(const Bytes& data) {
	if (data.empty()) return std::nullopt;   // the writer's first check
	XLIVE_PROTECTED_DATA_INFORMATION info{8, 0};
	HANDLE context = nullptr;
	if (FAILED(api::XLiveCreateProtectedDataContext(&info, &context))) return std::nullopt;
	DWORD crc = Crc32(data.data(), data.size());
	DWORD cb = 0;
	api::XLiveProtectData(reinterpret_cast<BYTE*>(&crc), 4, nullptr, &cb, context);   // the size; the result is ignored
	Bytes file(4 + data.size() + cb);
	const DWORD size = static_cast<DWORD>(data.size());
	std::memcpy(file.data(), &size, 4);
	if (size) std::memcpy(file.data() + 4, data.data(), size);
	const HRESULT hr = api::XLiveProtectData(reinterpret_cast<BYTE*>(&crc), 4, file.data() + 4 + size, &cb, context);
	api::XLiveCloseProtectedDataContext(context);
	if (FAILED(hr)) return std::nullopt;
	return file;
}

// C 0x5CBEE0: the data of an envelope the game accepts, or nothing.
std::optional<Bytes> ReadEnvelope(const Bytes& file) {
	const int total = static_cast<int>(file.size());
	if (total <= 4) return std::nullopt;
	int size = 0;
	std::memcpy(&size, file.data(), 4);
	const int start = size + 4;
	if (start >= total || start < 0) return std::nullopt;
	const DWORD crc = size > 0 ? Crc32(file.data() + 4, static_cast<size_t>(size)) : 0xFFFFFFFFu;
	const BYTE* blob = file.data() + start;
	const DWORD blobSize = static_cast<DWORD>(total - start);
	DWORD back = 0, cb = 0;
	HANDLE context = nullptr;
	api::XLiveUnprotectData(blob, blobSize, nullptr, &cb, &context);
	HRESULT hr = E_FAIL;
	bool reject = cb != 4;
	if (!reject) {
		hr = api::XLiveUnprotectData(blob, blobSize, reinterpret_cast<BYTE*>(&back), &cb, &context);
		XLIVE_PROTECTED_DATA_INFORMATION info{8, 0};
		XUSER_SIGNIN_INFO signin{};
		reject = SUCCEEDED(hr) && SUCCEEDED(api::XLiveQueryProtectedDataInformation(context, &info)) && (info.dwFlags & 1) &&
			api::XUserGetSigninInfo(0, kSigninInfoOnlineXuidOnly, &signin) == ERROR_SUCCESS && signin.xuid;
	}
	api::XLiveCloseProtectedDataContext(context);
	if (reject) return std::nullopt;
	if (FAILED(hr)) back = 0;
	if (back != crc) return std::nullopt;
	return Bytes(file.begin() + 4, file.begin() + 4 + size);
}

Bytes ReadFile(const fs::path& path) {
	std::ifstream in(path, std::ios::binary);
	return Bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

void WriteFile(const fs::path& path, const Bytes& bytes) {
	std::ofstream out(path, std::ios::binary | std::ios::trunc);
	out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
	CHECK(out.good());
}

fs::path TempRoot(const wchar_t* name) {
	wchar_t base[MAX_PATH];
	GetTempPathW(MAX_PATH, base);
	const fs::path root = fs::path(base) / (std::wstring(L"sfxt-saves-") + name + L"-" + std::to_wstring(GetCurrentProcessId()));
	std::error_code ec;
	fs::remove_all(root, ec);
	fs::create_directories(root);
	return root;
}

void MadeUpEnvelopes() {
	Bytes data(1000);
	for (size_t i = 0; i < data.size(); ++i) data[i] = static_cast<BYTE>(i * 7 + 3);
	const std::optional<Bytes> file = WriteEnvelope(data);
	CHECK(file.has_value());
	CHECK_EQ(file->size(), data.size() + 8);
	uint32_t tail = 0;
	std::memcpy(&tail, file->data() + 4 + data.size(), 4);
	CHECK_EQ(tail, Crc32(data.data(), data.size()));   // the CRC itself: protecting is a copy
	const std::optional<Bytes> back = ReadEnvelope(*file);
	CHECK(back.has_value() && *back == data);

	Bytes wrongCrc = *file;
	wrongCrc.back() ^= 1;
	CHECK(!ReadEnvelope(wrongCrc));
	Bytes wrongData = *file;
	wrongData[10] ^= 1;
	CHECK(!ReadEnvelope(wrongData));
	Bytes longTail = *file;   // 16 protected bytes, as a GFWL-protected blob would be: refused (stub and Ember alike)
	longTail.insert(longTail.end(), 12, 0);
	CHECK(!ReadEnvelope(longTail));
	Bytes shortTail(file->begin(), file->end() - 1);
	CHECK(!ReadEnvelope(shortTail));
	CHECK((!ReadEnvelope(Bytes{1, 0, 0, 0})));
	// An empty payload is never written; read, its CRC is -1 (C 0x5CBEE0 skips C 0x768FA0 for size 0).
	CHECK(!WriteEnvelope(Bytes{}));
	CHECK((ReadEnvelope(Bytes{0, 0, 0, 0, 0xFF, 0xFF, 0xFF, 0xFF}).has_value()));
	CHECK((!ReadEnvelope(Bytes{0, 0, 0, 0, 0, 0, 0, 0})));
}

void ANewProfileGetsTheOfflineFolder() {
	XUSER_SIGNIN_INFO info{};
	CHECK_EQ(api::XUserGetSigninInfo(0, kSigninInfoOfflineXuidOnly, &info), DWORD{ERROR_SUCCESS});
	wchar_t folder[17];
	std::swprintf(folder, 17, L"%016I64x", info.xuid);   // C 0x7F933F
	CHECK(std::wstring(folder) == sfxt::firststart::kOfflineFolder);
	CHECK(std::wstring(folder) == L"1000100010001000");
	XUSER_SIGNIN_INFO online{};
	CHECK_EQ(api::XUserGetSigninInfo(0, kSigninInfoOnlineXuidOnly, &online), DWORD{ERROR_SUCCESS});
	CHECK(online.xuid != 0);   // why the protected data's flags must stay 0
}

fs::path SeedFolder() {
	wchar_t value[MAX_PATH];
	const DWORD n = GetEnvironmentVariableW(L"SFXT_SAVE_SEED", value, MAX_PATH);
	if (n && n < MAX_PATH) return fs::path(std::wstring(value, n));
	return L"D:\\sfxt-re\\tmp\\e2e-seeds\\past-unlock\\CAPCOM\\SFTK\\savedata\\1000100010001000";
}

struct Stamp {
	uintmax_t size;
	fs::file_time_type time;
	bool operator==(const Stamp& o) const { return size == o.size && time == o.time; }
};

std::vector<Stamp> Stamps(const fs::path& folder) {
	std::vector<Stamp> out;
	for (const auto& e : fs::directory_iterator(folder))
		if (e.is_regular_file()) out.push_back(Stamp{e.file_size(), e.last_write_time()});
	return out;
}

// Every file of the folder loads, and its data written again is the same file.
size_t CheckEveryFileLoads(const fs::path& folder) {
	size_t files = 0;
	for (const auto& e : fs::directory_iterator(folder)) {
		if (!e.is_regular_file()) continue;
		const Bytes file = ReadFile(e.path());
		const std::optional<Bytes> data = ReadEnvelope(file);
		if (!data) std::fprintf(stderr, "%ls does not load\n", e.path().c_str());
		CHECK(data.has_value());
		const std::optional<Bytes> again = WriteEnvelope(*data);
		CHECK(again.has_value());
		if (*again != file) std::fprintf(stderr, "%ls is not written back the same\n", e.path().c_str());
		CHECK(*again == file);
		++files;
	}
	return files;
}

void TheSeedSaveLoadsTheSame(const fs::path& work) {
	const fs::path seed = SeedFolder();
	std::error_code ec;
	if (!fs::is_regular_file(seed / L"save.dat", ec)) {
		std::printf("no seed save at %ls (SFXT_SAVE_SEED): the existing-save check is skipped\n", seed.c_str());
		return;
	}
	const std::vector<Stamp> before = Stamps(seed);
	const fs::path copy = work / L"seed";
	fs::create_directories(copy);
	for (const auto& e : fs::directory_iterator(seed))
		if (e.is_regular_file()) fs::copy_file(e.path(), copy / e.path().filename());
	const size_t files = CheckEveryFileLoads(copy);
	CHECK(files >= 2);   // save.dat and LIST at least; a first start makes 602
	CHECK(ReadEnvelope(ReadFile(copy / L"save.dat")).has_value());
	CHECK(Stamps(seed) == before);   // the original only read
	std::printf("seed save %ls: %zu files load and write back byte for byte\n", seed.c_str(), files);

	// Copied into Ember's own Documents from an XLiveLessNess-named folder (as the launcher does it once the player says
	// Copy), the copy still loads.
	const fs::path player = work / L"player-seed", ember = work / L"ember-seed";
	const fs::path xlln = sfxt::firststart::SaveRoot(player) / L"e00000001234abcd";
	fs::create_directories(xlln);
	for (const auto& e : fs::directory_iterator(copy)) fs::copy_file(e.path(), xlln / e.path().filename());
	const auto found = sfxt::firststart::NewestSave(player);
	CHECK(found.folder == xlln);
	CHECK(sfxt::firststart::CopySave(found, player, ember, ec));
	CHECK_EQ(CheckEveryFileLoads(sfxt::firststart::SaveRoot(ember) / sfxt::firststart::kOfflineFolder), files);
}

void Touch(const fs::path& file, const char* text, int ageSeconds) {
	fs::create_directories(file.parent_path());
	WriteFile(file, Bytes(text, text + std::strlen(text)));
	fs::last_write_time(file, fs::file_time_type::clock::now() - std::chrono::seconds(ageSeconds));
}

Bytes Text(const char* text) { return Bytes(text, text + std::strlen(text)); }

// Ember keeps its own save (FirstStart.hxx): a copy on Copy, the player's own files only read, a failed copy that leaves
// nothing of its own behind (and keeps what was there). Made-up saves under made-up Documents folders (player1, player2); no real save is touched.
void ASaveIsCopiedOnlyWhenAsked(const fs::path& work) {
	namespace first = sfxt::firststart;
	const fs::path player = work / L"player1-documents", ember = work / L"player1-ember";
	const fs::path root = first::SaveRoot(player);
	CHECK(first::NewestSave(player).folder.empty());   // no savedata at all
	CHECK(first::NewestSave(ember).folder.empty());   // Ember has no save of its own yet: the launcher may ask

	// An older Ember's (XLLN offline XUID, newest), a pure Community Fix one (XLLN online XUID, older), the Steam game's,
	// and things that are not saves (a folder without save.dat, a name that is not a XUID).
	const fs::path beta = root / L"e0000000a1b2c3d4";
	Touch(beta / L"save.dat", "beta save", 10);
	Touch(beta / L"LIST", "beta list", 10);
	Touch(beta / L"0", "slot 0", 10);
	Touch(root / L"000900006b809b4c" / L"save.dat", "older save", 1000);
	Touch(root / first::kOfflineFolder / L"save.dat", "steam save", 2000);
	Touch(root / L"00090000f289caf6" / L"LIST", "no save", 1);
	Touch(root / L"notes" / L"save.dat", "not a xuid", 1);
	Touch(first::GameRoot(player) / L"config.ini", "[display]", 10);
	Touch(first::GameRoot(player) / L"input.ini", "[pad]", 10);
	const auto found = first::NewestSave(player);
	CHECK(found.folder == beta);

	std::error_code ec;
	CHECK(first::CopySave(found, player, ember, ec));
	const fs::path offline = first::SaveRoot(ember) / first::kOfflineFolder;
	CHECK(ReadFile(offline / L"save.dat") == Text("beta save"));
	CHECK(ReadFile(offline / L"LIST") == Text("beta list"));
	CHECK(ReadFile(offline / L"0") == Text("slot 0"));
	CHECK(ReadFile(first::GameRoot(ember) / L"config.ini") == Text("[display]"));
	CHECK(ReadFile(first::GameRoot(ember) / L"input.ini") == Text("[pad]"));
	CHECK(ReadFile(beta / L"save.dat") == Text("beta save"));   // the originals only read
	CHECK(ReadFile(first::GameRoot(player) / L"config.ini") == Text("[display]"));
	CHECK(first::NewestSave(ember).folder == offline);

	// A folder without save.dat is no save to copy, with its reason; nothing is made.
	const fs::path failed = work / L"player2-ember";
	CHECK(!first::CopySave({root / L"00090000f289caf6", {}}, player, failed, ec));
	CHECK(ec == std::errc::no_such_file_or_directory);
	CHECK(!fs::exists(first::SaveRoot(failed) / first::kOfflineFolder / L"LIST"));

	// Ember made a save of its own meanwhile (a drop-in start): Copy replaces it and keeps it beside, under kKeptSuffix.
	const fs::path own = work / L"player2-own";
	const fs::path ownOffline = first::SaveRoot(own) / first::kOfflineFolder;
	Touch(ownOffline / L"save.dat", "ember save", 5);
	Touch(first::GameRoot(own) / L"config.ini", "ember config", 5);
	ec.clear();
	CHECK(first::CopySave(found, player, own, ec));
	CHECK(ReadFile(ownOffline / L"save.dat") == Text("beta save"));
	CHECK(ReadFile(first::GameRoot(own) / L"config.ini") == Text("[display]"));
	CHECK(ReadFile((fs::path(ownOffline) += first::kKeptSuffix) / L"save.dat") == Text("ember save"));
	CHECK(ReadFile(fs::path(first::GameRoot(own) / L"config.ini") += first::kKeptSuffix) == Text("ember config"));

	// A copy that fails part way (a slot file of the player's held open without sharing) takes back what it made, puts
	// Ember's own save and settings back, and says why.
	const fs::path blocked = work / L"player2-blocked";
	const fs::path blockedOffline = first::SaveRoot(blocked) / first::kOfflineFolder;
	Touch(blockedOffline / L"save.dat", "ember save", 5);
	Touch(first::GameRoot(blocked) / L"config.ini", "ember config", 5);
	FILE* held = _wfsopen((beta / L"0").c_str(), L"rb", _SH_DENYRW);
	CHECK(held != nullptr);
	ec.clear();
	CHECK(!first::CopySave(found, player, blocked, ec));
	if (held) fclose(held);
	CHECK(ec && ec != std::errc::no_such_file_or_directory);
	CHECK(ReadFile(blockedOffline / L"save.dat") == Text("ember save"));   // Ember's own, back in place
	CHECK(!fs::exists(blockedOffline / L"LIST"));                           // made by this copy: taken back
	CHECK(!fs::exists(fs::path(blockedOffline) += first::kKeptSuffix));
	CHECK(ReadFile(first::GameRoot(blocked) / L"config.ini") == Text("ember config"));	CHECK(first::IsSaveFolderName(L"e0000000a1b2c3d4") && !first::IsSaveFolderName(L"E0000000A1B2C3D4") &&
		!first::IsSaveFolderName(L"e0000000a1b2c3d"));
}
} // namespace

int main() {
	const fs::path work = TempRoot(L"test");
	MadeUpEnvelopes();   // the user is signed in online, as in the game: its online XUID is nonzero
	ANewProfileGetsTheOfflineFolder();
	TheSeedSaveLoadsTheSame(work);
	ASaveIsCopiedOnlyWhenAsked(work);
	std::error_code ec;
	fs::remove_all(work, ec);
	std::puts("SfxtXliveSaves: ok");
	return 0;
}
