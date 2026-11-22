#include "Patch.hxx"

#include <bcrypt.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <set>
#include <sstream>
#include <unordered_map>

#include <nlohmann/json.hpp>

#pragma comment(lib, "bcrypt.lib")

namespace sfxt::patch {
namespace {

constexpr char kDeltaMagic[4] = {'E', 'D', 'L', '1'};
constexpr size_t kBlock = 32;          // delta match granularity
constexpr uint64_t kRoll = 0x100000001B3ull;

std::string Hex(const uint8_t* bytes, size_t n) {
	static const char* digits = "0123456789abcdef";
	std::string out(n * 2, '0');
	for (size_t i = 0; i < n; ++i) {
		out[2 * i] = digits[bytes[i] >> 4];
		out[2 * i + 1] = digits[bytes[i] & 15];
	}
	return out;
}

bool Unhex(const std::string& hex, uint8_t* out, size_t n) {
	if (hex.size() != n * 2) return false;
	for (size_t i = 0; i < n; ++i) {
		unsigned v = 0;
		for (int j = 0; j < 2; ++j) {
			const char c = hex[2 * i + j];
			v <<= 4;
			if (c >= '0' && c <= '9') v |= c - '0';
			else if (c >= 'a' && c <= 'f') v |= c - 'a' + 10;
			else if (c >= 'A' && c <= 'F') v |= c - 'A' + 10;
			else return false;
		}
		out[i] = static_cast<uint8_t>(v);
	}
	return true;
}

// One SHA-256 provider for the process (BCrypt: on every Windows since Vista, and in Wine/Proton).
BCRYPT_ALG_HANDLE Sha256Provider() {
	static BCRYPT_ALG_HANDLE alg = [] {
		BCRYPT_ALG_HANDLE h = nullptr;
		if (BCryptOpenAlgorithmProvider(&h, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) h = nullptr;
		return h;
	}();
	return alg;
}

class Hasher {
public:
	Hasher() {
		if (BCRYPT_ALG_HANDLE alg = Sha256Provider()) BCryptCreateHash(alg, &hash_, nullptr, 0, nullptr, 0, 0);
	}
	~Hasher() {
		if (hash_) BCryptDestroyHash(hash_);
	}
	void Add(const void* data, size_t n) {
		auto* p = static_cast<const uint8_t*>(data);
		while (hash_ && n) {
			const ULONG chunk = static_cast<ULONG>(std::min<size_t>(n, 1u << 30));
			BCryptHashData(hash_, const_cast<PUCHAR>(p), chunk, 0);
			p += chunk;
			n -= chunk;
		}
	}
	std::string Hex() {
		uint8_t out[32];
		if (!hash_ || BCryptFinishHash(hash_, out, sizeof out, 0) < 0) return {};
		return patch::Hex(out, sizeof out);
	}

private:
	BCRYPT_HASH_HANDLE hash_ = nullptr;
};

void Put64(std::vector<uint8_t>& out, uint64_t v) {
	for (int i = 0; i < 8; ++i) out.push_back(static_cast<uint8_t>(v >> (8 * i)));
}
void Put32(std::vector<uint8_t>& out, uint32_t v) {
	for (int i = 0; i < 4; ++i) out.push_back(static_cast<uint8_t>(v >> (8 * i)));
}
void PutSha(std::vector<uint8_t>& out, const std::string& hex) {
	uint8_t raw[32] = {};
	Unhex(hex, raw, 32);
	out.insert(out.end(), raw, raw + 32);
}

struct Reader {
	const std::vector<uint8_t>& d;
	size_t at = 0;
	bool ok = true;
	uint64_t Get(int bytes) {
		if (at + bytes > d.size()) {
			ok = false;
			return 0;
		}
		uint64_t v = 0;
		for (int i = 0; i < bytes; ++i) v |= uint64_t(d[at + i]) << (8 * i);
		at += bytes;
		return v;
	}
	std::string Sha() {
		if (at + 32 > d.size()) {
			ok = false;
			return {};
		}
		at += 32;
		return Hex(&d[at - 32], 32);
	}
};

uint64_t BlockHash(const uint8_t* p) {
	uint64_t h = 0;
	for (size_t i = 0; i < kBlock; ++i) h = h * kRoll + p[i];
	return h;
}

std::wstring Join(const std::wstring& dir, const std::string& relative) {
	std::wstring rel = Widen(relative);
	for (auto& c : rel)
		if (c == L'/') c = L'\\';
	if (dir.empty()) return rel;
	return dir + (dir.back() == L'\\' || dir.back() == L'/' ? L"" : L"\\") + rel;
}

std::wstring FullPath(const std::wstring& path) {
	wchar_t buffer[MAX_PATH * 4];
	const DWORD n = GetFullPathNameW(path.c_str(), static_cast<DWORD>(std::size(buffer)), buffer, nullptr);
	std::wstring out = n && n < std::size(buffer) ? std::wstring(buffer, n) : path;
	while (out.size() > 3 && (out.back() == L'\\' || out.back() == L'/')) out.pop_back();
	return out;
}

// The file has the target's bytes. quick: a content/media file whose size no other known state of it has is
// taken on its size alone (the launcher's check at every start); gameplay and hashed files are always hashed.
bool Matches(const std::wstring& path, const File& f, bool quick) {
	const int64_t size = FileSize(path);
	if (size != f.size) return false;
	if (quick && f.cls != "gameplay" && !f.hashed) {
		bool ambiguous = false;
		for (const auto& [name, s] : f.states) ambiguous |= s.kind == State::Other && s.size == f.size;
		if (!ambiguous) return true;
	}
	return Sha256File(path) == f.sha256;
}

// Copies src to dest through dest.tmp, keeping it only when it hashes to sha256.
bool CopyVerified(const std::wstring& src, const std::wstring& dest, const std::string& sha256) {
	MakeDirectories(dest.substr(0, dest.find_last_of(L'\\')));
	const std::wstring tmp = dest + L".tmp";
	if (!CopyFileW(src.c_str(), tmp.c_str(), FALSE)) return false;
	SetFileAttributesW(tmp.c_str(), FILE_ATTRIBUTE_NORMAL);
	if (Sha256File(tmp) != sha256 || !MoveFileExW(tmp.c_str(), dest.c_str(), MOVEFILE_REPLACE_EXISTING)) {
		DeleteFileW(tmp.c_str());
		return false;
	}
	return true;
}

} // namespace

std::string Key(const std::string& path) {
	std::string k;
	k.reserve(path.size());
	for (char c : path) k += c == '/' ? '\\' : (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
	while (k.rfind(".\\", 0) == 0) k.erase(0, 2);
	while (!k.empty() && k[0] == '\\') k.erase(0, 1);
	return k;
}

std::wstring Widen(const std::string& utf8) {
	if (utf8.empty()) return {};
	std::wstring out(MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0), L'\0');
	MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), static_cast<int>(out.size()));
	return out;
}

std::string Narrow(const std::wstring& wide) {
	if (wide.empty()) return {};
	std::string out(WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr), '\0');
	WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), out.data(), static_cast<int>(out.size()), nullptr, nullptr);
	return out;
}

std::string Sha256(const void* data, size_t size) {
	Hasher h;
	h.Add(data, size);
	return h.Hex();
}

std::string Sha256File(const std::wstring& path) {
	HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
	if (f == INVALID_HANDLE_VALUE) return {};
	Hasher h;
	std::vector<uint8_t> buffer(1 << 20);
	DWORD n = 0;
	bool ok = true;
	while ((ok = ::ReadFile(f, buffer.data(), static_cast<DWORD>(buffer.size()), &n, nullptr) != 0) && n) h.Add(buffer.data(), n);
	CloseHandle(f);
	return ok ? h.Hex() : std::string();
}

bool ReadFile(const std::wstring& path, std::vector<uint8_t>& out) {
	std::ifstream in(path, std::ios::binary);
	if (!in) return false;
	in.seekg(0, std::ios::end);
	out.resize(static_cast<size_t>(in.tellg()));
	in.seekg(0);
	return out.empty() || static_cast<bool>(in.read(reinterpret_cast<char*>(out.data()), out.size()));
}

bool WriteFileAtomic(const std::wstring& path, const std::vector<uint8_t>& data) {
	MakeDirectories(path.substr(0, path.find_last_of(L'\\')));
	const std::wstring tmp = path + L".tmp";
	{
		std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
		if (!out || !out.write(reinterpret_cast<const char*>(data.data()), data.size())) return false;
	}
	if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
		DeleteFileW(tmp.c_str());
		return false;
	}
	return true;
}

bool MakeDirectories(const std::wstring& dir) {
	if (dir.empty()) return true;
	const DWORD a = GetFileAttributesW(dir.c_str());
	if (a != INVALID_FILE_ATTRIBUTES) return (a & FILE_ATTRIBUTE_DIRECTORY) != 0;
	const size_t slash = dir.find_last_of(L"\\/");
	if (slash != std::wstring::npos && slash > 2) MakeDirectories(dir.substr(0, slash));
	return CreateDirectoryW(dir.c_str(), nullptr) || GetLastError() == ERROR_ALREADY_EXISTS;
}

int64_t FileSize(const std::wstring& path) {
	WIN32_FILE_ATTRIBUTE_DATA a;
	if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &a) || (a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) return -1;
	return (int64_t(a.nFileSizeHigh) << 32) | a.nFileSizeLow;
}

bool Inside(const std::wstring& folder, const std::wstring& path) {
	std::wstring a = FullPath(folder), b = FullPath(path);
	if (a.empty() || b.size() < a.size()) return false;
	if (CompareStringOrdinal(a.c_str(), static_cast<int>(a.size()), b.c_str(), static_cast<int>(a.size()), TRUE) != CSTR_EQUAL) return false;
	return b.size() == a.size() || b[a.size()] == L'\\' || a.back() == L'\\';
}

std::vector<uint8_t> MakeDelta(const std::vector<uint8_t>& base, const std::vector<uint8_t>& target) {
	std::vector<uint8_t> out(kDeltaMagic, kDeltaMagic + 4);
	Put64(out, base.size());
	PutSha(out, Sha256(base.data(), base.size()));
	Put64(out, target.size());
	PutSha(out, Sha256(target.data(), target.size()));
	// Base blocks (every offset of a small base, so only the edits are added; block-aligned ones of a large
	// one); the target is scanned at every offset with a rolling hash.
	const size_t step = base.size() < (8u << 20) ? 1 : kBlock;
	std::unordered_map<uint64_t, size_t> blocks;
	blocks.reserve(base.size() / step + 1);
	if (base.size() >= kBlock) {
		uint64_t top0 = 1;
		for (size_t i = 1; i < kBlock; ++i) top0 *= kRoll;
		uint64_t bh = BlockHash(&base[0]);
		for (size_t i = 0; i + kBlock <= base.size(); ++i) {
			if (i % step == 0) blocks.emplace(bh, i);
			if (i + kBlock < base.size()) bh = (bh - base[i] * top0) * kRoll + base[i + kBlock];
		}
	}
	uint64_t top = 1; // kRoll^(kBlock-1)
	for (size_t i = 1; i < kBlock; ++i) top *= kRoll;
	std::vector<uint8_t> pending;
	auto flush = [&] {
		for (size_t at = 0; at < pending.size();) {
			const uint32_t n = static_cast<uint32_t>(std::min<size_t>(pending.size() - at, 0x7FFFFFFF));
			out.push_back(2);
			Put32(out, n);
			out.insert(out.end(), pending.begin() + at, pending.begin() + at + n);
			at += n;
		}
		pending.clear();
	};
	size_t p = 0;
	const size_t n = target.size();
	uint64_t h = n >= kBlock ? BlockHash(&target[0]) : 0;
	while (p < n) {
		if (p + kBlock <= n) {
			auto it = blocks.find(h);
			if (it != blocks.end() && !memcmp(&base[it->second], &target[p], kBlock)) {
				size_t off = it->second;
				size_t len = kBlock, back = 0;
				while (p + len < n && off + len < base.size() && base[off + len] == target[p + len]) ++len;
				while (!pending.empty() && off > 0 && base[off - 1] == pending.back()) { // grow it backwards
					pending.pop_back();
					--off;
					++len;
					++back;
				}
				flush();
				for (size_t at = 0; at < len;) {
					const uint32_t chunk = static_cast<uint32_t>(std::min<size_t>(len - at, 0x7FFFFFFF));
					out.push_back(1);
					Put64(out, off + at);
					Put32(out, chunk);
					at += chunk;
				}
				p += len - back;
				if (p + kBlock <= n) h = BlockHash(&target[p]);
				continue;
			}
		}
		pending.push_back(target[p]);
		if (p + kBlock < n) h = (h - target[p] * top) * kRoll + target[p + kBlock];
		++p;
	}
	flush();
	out.push_back(0);
	return out;
}

bool ApplyDelta(const std::vector<uint8_t>& base, const std::vector<uint8_t>& delta, std::vector<uint8_t>& target, std::string& error) {
	Reader r{delta};
	if (delta.size() < 4 || memcmp(delta.data(), kDeltaMagic, 4)) return error = "not an Ember delta", false;
	r.at = 4;
	const uint64_t baseSize = r.Get(8);
	const std::string baseSha = r.Sha();
	const uint64_t targetSize = r.Get(8);
	const std::string targetSha = r.Sha();
	if (!r.ok) return error = "truncated delta header", false;
	if (base.size() != baseSize || Sha256(base.data(), base.size()) != baseSha) return error = "the base is not the file this delta was made for", false;
	target.clear();
	target.reserve(static_cast<size_t>(targetSize));
	for (;;) {
		const uint64_t op = r.Get(1);
		if (!r.ok) return error = "truncated delta", false;
		if (op == 0) break;
		if (op == 1) {
			const uint64_t off = r.Get(8), len = r.Get(4);
			if (!r.ok || off + len > base.size() || target.size() + len > targetSize) return error = "bad copy op", false;
			target.insert(target.end(), base.begin() + static_cast<size_t>(off), base.begin() + static_cast<size_t>(off + len));
		} else if (op == 2) {
			const uint64_t len = r.Get(4);
			if (!r.ok || r.at + len > delta.size() || target.size() + len > targetSize) return error = "bad add op", false;
			target.insert(target.end(), delta.begin() + r.at, delta.begin() + r.at + static_cast<size_t>(len));
			r.at += static_cast<size_t>(len);
		} else {
			return error = "unknown delta op", false;
		}
	}
	if (target.size() != targetSize || Sha256(target.data(), target.size()) != targetSha) return error = "the result is not the delta's target", false;
	return true;
}

const File* Manifest::Find(const std::string& path) const {
	auto it = index.find(Key(path));
	return it == index.end() ? nullptr : &files[it->second];
}

std::string Manifest::Name(const std::string& source) const {
	auto it = names.find(source);
	return it == names.end() || it->second.empty() ? source : it->second;
}

const Exe* Manifest::FindExe(const std::string& sha256) const {
	for (const Exe& e : executables)
		if (e.sha256 == sha256) return &e;
	return nullptr;
}

bool ParseManifest(const std::string& text, Manifest& m, std::string& error) {
	using nlohmann::json;
	try {
		const json j = json::parse(text);
		if (j.value("format", 0) != 1) return error = "unknown manifest format", false;
		m = {};
		m.id = j.value("id", "");
		m.version = j.value("version", "");
		m.title = j.value("title", "");
		m.target = j.value("target", "");
		for (const json& s : j.value("sources", json::array())) {
			const std::string id = s.value("id", "");
			m.sources.push_back(id);
			if (s.contains("name")) m.names[id] = s.value("name", "");
			if (s.value("outdated", false)) m.outdated.insert(id);
		}
		for (const json& e : j.value("executables", json::array())) {
			Exe x;
			x.sha256 = e.value("sha256", "");
			x.name = e.value("name", "");
			x.build = e["build"].is_string() ? e["build"].get<std::string>() : "";
			x.size = e.value("size", int64_t(0));
			x.supported = e.value("supported", false);
			m.executables.push_back(x);
		}
		for (const json& e : j.at("files")) {
			File f;
			f.path = e.at("path").get<std::string>();
			f.size = e.at("size").get<int64_t>();
			f.sha256 = e.at("sha256").get<std::string>();
			f.cls = e.value("class", "content");
			f.hashed = e.value("hashed", false);
			const json states = e.value("states", json::object());
			for (const auto& [name, s] : states.items()) {
				State st;
				if (s.is_string()) st.kind = s.get<std::string>() == "target" ? State::Target : State::Absent;
				else {
					st.kind = State::Other;
					st.size = s.value("size", int64_t(-1));
					st.sha256 = s.value("sha256", "");
				}
				f.states[name] = st;
			}
			for (const json& c : e.value("copy", json::array())) f.copy.push_back({c.value("source", ""), c.value("path", "")});
			if (e.contains("delta")) {
				f.deltaBase = e["delta"].value("base", "");
				f.deltaFile = e["delta"].value("file", "");
				f.deltaBasePath = e["delta"].value("basePath", "");
			}
			m.index[Key(f.path)] = m.files.size();
			m.files.push_back(std::move(f));
		}
	} catch (const std::exception& ex) {
		error = ex.what();
		return false;
	}
	return true;
}

bool LoadManifest(const std::wstring& path, Manifest& out, std::string& error) {
	std::vector<uint8_t> bytes;
	if (!ReadFile(path, bytes)) return error = "cannot read " + Narrow(path), false;
	return ParseManifest(std::string(bytes.begin(), bytes.end()), out, error);
}

std::vector<std::string> ReadOverlayIndex(const std::wstring& overlay) {
	std::vector<std::string> out;
	std::ifstream in(Join(overlay, "overlay.txt"));
	for (std::string line; std::getline(in, line);) {
		while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
		if (line.size() >= 3 && static_cast<uint8_t>(line[0]) == 0xEF) line.erase(0, 3); // UTF-8 BOM
		if (!line.empty() && line[0] != '#') out.push_back(line);
	}
	return out;
}

bool WriteOverlayIndex(const std::wstring& overlay, const Manifest& m, const std::vector<std::string>& paths) {
	std::string text = "# Ember SFxT Patch overlay: " + m.id + " " + m.version + ". One path per line, relative to the game folder.\n";
	for (const std::string& p : paths) text += p + "\n";
	return WriteFileAtomic(Join(overlay, "overlay.txt"), std::vector<uint8_t>(text.begin(), text.end()));
}

Detection Detect(const std::wstring& game, const std::wstring& overlay, const Manifest& m, bool quick) {
	Detection d;
	d.exeSha = Sha256File(Join(game, "SFTK.exe"));
	const Exe* exe = m.FindExe(d.exeSha);
	d.exeName = exe ? exe->name : "unknown";
	d.exeBuild = exe ? exe->build : "";
	d.exeSupported = exe && exe->supported;
	std::set<std::string> served;
	if (!overlay.empty())
		for (const std::string& p : ReadOverlayIndex(overlay)) served.insert(Key(p));
	for (const std::string& s : m.sources)
		if (s != m.target) d.scores[s] = 0;
	size_t gameIsTarget = 0;
	for (const File& f : m.files) {
		++d.files;
		const std::wstring path = Join(game, f.path);
		// This folder's own state of the file: its hash, or "absent", or "size:<n>" when no known state has that size.
		std::string state = "absent";
		if (const int64_t size = FileSize(path); size >= 0) {
			std::set<std::string> sameSize;
			if (size == f.size) sameSize.insert(f.sha256);
			for (const auto& [name, s] : f.states)
				if (s.kind == State::Other && s.size == size) sameSize.insert(s.sha256);
			if (quick && f.cls != "gameplay" && !f.hashed && sameSize.size() == 1) state = *sameSize.begin();
			else if (quick && sameSize.empty()) state = "size:" + std::to_string(size);
			else state = Sha256File(path);
		}
		for (auto& [name, score] : d.scores) {
			auto it = f.states.find(name);
			const State s = it == f.states.end() ? State{} : it->second;
			const std::string want = s.kind == State::Target ? f.sha256 : s.kind == State::Absent ? "absent" : s.sha256;
			score += want == state;
		}
		bool ok = state == f.sha256;
		gameIsTarget += ok;
		if (!ok && served.count(Key(f.path))) ok = Matches(Join(overlay, f.path), f, quick);
		d.linedUp += ok;
		if (f.cls == "gameplay") {
			++d.gameplayFiles;
			d.gameplayLinedUp += ok;
		}
		if (!ok && f.cls != "media") d.failing.push_back(f.path);
	}
	const auto best = std::max_element(d.scores.begin(), d.scores.end(), [](auto& a, auto& b) { return a.second < b.second; });
	if (gameIsTarget == d.files) d.data = m.target;
	else if (best != d.scores.end() && best->second == d.files) d.data = best->first;
	else if (best != d.scores.end()) d.data = "unknown (closest " + best->first + ": " + std::to_string(best->second) + "/" + std::to_string(d.files) + ")";
	else d.data = "unknown";
	return d;
}

BuildResult BuildOverlay(const std::wstring& game, const std::wstring& overlay, const std::wstring& givenReference,
                         const std::wstring& package, const Manifest& m, bool skipMedia, bool quick, const Logger& log) {
	BuildResult r;
	std::wstring reference = givenReference;
	if (!reference.empty()) { // never across releases: a reference folder of another release (Complete PC Fix v1.1) lends nothing
		const std::string release = Release(m, FolderResolver(reference));
		if (release != m.target) {
			log("reference folder " + Narrow(reference) + " holds " + (release.empty() ? std::string("unknown") : m.Name(release)) + " data, not " +
			    m.Name(m.target) + ": ignored");
			reference.clear();
		}
	}
	if (overlay.empty() || Inside(game, overlay) || Inside(overlay, game)) {
		log("refused: the overlay must be a folder of its own, outside the game folder");
		r.missing = m.files.size();
		return r;
	}
	if (!reference.empty() && Inside(reference, overlay)) {
		log("refused: the overlay must not be inside the reference folder");
		r.missing = m.files.size();
		return r;
	}
	MakeDirectories(FullPath(overlay));
	std::vector<std::string> served;
	for (const File& f : m.files) {
		if (skipMedia && f.cls == "media") continue;
		const std::wstring dest = Join(overlay, f.path);
		if (Matches(Join(game, f.path), f, true)) {
			++r.have;
			if (FileSize(dest) >= 0) DeleteFileW(dest.c_str()); // the game has it now: serve the game's
			continue;
		}
		if (Matches(dest, f, quick)) {
			++r.kept;
			served.push_back(f.path);
			continue;
		}
		bool done = false;
		for (const CopyFrom& c : f.copy) { // the same bytes elsewhere in the player's own install
			const std::wstring src = Join(game, c.path);
			if (FileSize(src) == f.size && CopyVerified(src, dest, f.sha256)) {
				++r.copied;
				done = true;
				break;
			}
		}
		if (!done && !f.deltaFile.empty()) { // an Ember delta against the player's own file (this path or basePath)
			std::vector<uint8_t> base, delta, out;
			std::string error;
			const std::wstring basePath = Join(game, f.deltaBasePath.empty() ? f.path : f.deltaBasePath);
			if (FileSize(basePath) >= 0 && Sha256File(basePath) == f.deltaBase && ReadFile(basePath, base) && ReadFile(Join(package, f.deltaFile), delta)) {
				if (ApplyDelta(base, delta, out, error) && WriteFileAtomic(dest, out)) {
					++r.patched;
					done = true;
				} else if (!error.empty()) {
					log(f.path + ": delta not applied: " + error);
				}
			}
		}
		if (!done && !reference.empty()) { // the player's own reference copy (e.g. their Complete Edition folder)
			const std::wstring src = Join(reference, f.path);
			if (FileSize(src) == f.size && CopyVerified(src, dest, f.sha256)) {
				++r.fromReference;
				done = true;
			}
		}
		if (done) {
			served.push_back(f.path);
		} else {
			++r.missing;
			r.missingPaths.push_back(f.path);
			if (FileSize(dest) >= 0) DeleteFileW(dest.c_str()); // a wrong overlay file is worse than none
		}
	}
	if (!WriteOverlayIndex(overlay, m, served)) log("could not write overlay.txt");
	return r;
}

std::string Fingerprint(const Manifest& m, const std::function<std::wstring(const std::string&)>& effective) {
	// FNV-1a: it only has to tell honest copies apart; the manifest's SHA-256 is the real check.
	unsigned long long gameplay = 1469598103934665603ull, content = gameplay;
	auto mix = [](unsigned long long& h, const void* data, size_t n) {
		for (size_t i = 0; i < n; ++i) h = (h ^ static_cast<const unsigned char*>(data)[i]) * 1099511628211ull;
	};
	std::vector<char> buffer(1 << 16);
	for (const File& f : m.files) {
		if (f.cls == "media") continue;
		const std::string key = Key(f.path);
		const std::wstring path = effective(f.path);
		if (f.cls == "gameplay") {
			mix(gameplay, key.data(), key.size() + 1);
			HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
			if (h == INVALID_HANDLE_VALUE) {
				mix(gameplay, "\xFF", 1); // missing
				continue;
			}
			DWORD n = 0;
			while (::ReadFile(h, buffer.data(), static_cast<DWORD>(buffer.size()), &n, nullptr) && n) mix(gameplay, buffer.data(), n);
			CloseHandle(h);
		} else {
			const int64_t size = FileSize(path);
			mix(content, key.data(), key.size() + 1);
			mix(content, &size, sizeof size);
			if (!f.hashed || size < 0) continue;
			const std::string sha = Sha256File(path); // its size does not tell two releases apart: its bytes do
			mix(content, sha.data(), sha.size());
		}
	}
	char text[200];
	snprintf(text, sizeof text, "patch=%s-%s;gameplay=%016llx;content=%016llx", m.id.c_str(), m.version.c_str(), gameplay, content);
	return text;
}

std::string Release(const Manifest& m, const std::function<std::wstring(const std::string&)>& effective) {
	std::vector<std::string> candidates{m.target};
	for (const std::string& s : m.sources)
		if (s != m.target) candidates.push_back(s);
	std::vector<bool> fits(candidates.size(), true);
	for (const File& f : m.files) {
		if (!f.hashed) continue;
		const std::wstring path = effective(f.path);
		const int64_t size = FileSize(path);
		std::string sha; // read once, only when a candidate's size says it could be that one
		for (size_t i = 0; i < candidates.size(); ++i) {
			if (!fits[i]) continue;
			State want{State::Target};
			if (i) {
				auto it = f.states.find(candidates[i]);
				want = it == f.states.end() ? State{} : it->second;
			}
			if (want.kind == State::Absent) {
				fits[i] = size < 0;
				continue;
			}
			const int64_t wantSize = want.kind == State::Target ? f.size : want.size;
			if (size != wantSize) {
				fits[i] = false;
				continue;
			}
			if (sha.empty()) sha = Sha256File(path);
			fits[i] = sha == (want.kind == State::Target ? f.sha256 : want.sha256);
		}
	}
	for (size_t i = 0; i < candidates.size(); ++i)
		if (fits[i]) return candidates[i];
	return {};
}

namespace {
// "v1.1" for "Complete PC Fix v1.1" against "Complete PC Fix v1.2" (the words after their common start), else the name.
std::string Short(const std::string& name, const std::string& other) {
	const size_t space = name.find_last_of(' ');
	if (space == std::string::npos || other.size() <= space || other.compare(0, space + 1, name, 0, space + 1)) return name;
	return name.substr(space + 1);
}
} // namespace

std::string OutdatedNote(const Manifest& m, const std::string& source) {
	const std::string name = m.Name(source), target = m.Name(m.target);
	return name + " found: Ember needs " + Short(target, name) + " (get it from the Community Fix links); online rooms are closed to " + Short(name, target);
}

std::string UpdateNote(const Manifest& m, const std::string& source) {
	const std::string name = m.Name(source), target = m.Name(m.target);
	return "This game is " + name + ": update it to " + Short(target, name);
}

std::string StaleReferenceNote(const Manifest& m, const std::wstring& reference) {
	const std::string release = Release(m, FolderResolver(reference));
	if (!m.Outdated(release)) return {};
	const std::string name = m.Name(release), target = m.Name(m.target);
	return "Your --patch-reference folder (" + Narrow(reference) + ") has " + name + " data. Ember needs " + Short(target, name) +
	       ": start SFxT Ember once with --patch-reference <a " + target + " folder>";
}

std::function<std::wstring(const std::string&)> FolderResolver(const std::wstring& folder) {
	return [folder](const std::string& relative) { return Join(folder, relative); };
}

std::function<std::wstring(const std::string&)> OverlayResolver(const std::wstring& game, const std::wstring& overlay) {
	std::set<std::string> served;
	for (const std::string& p : ReadOverlayIndex(overlay)) served.insert(Key(p));
	return [game, overlay, served](const std::string& relative) { return Join(served.count(Key(relative)) ? overlay : game, relative); };
}

} // namespace sfxt::patch
