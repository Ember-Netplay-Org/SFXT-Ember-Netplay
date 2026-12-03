// Unit tests of the Ember SFxT Patch core (Patch.cxx, Redirect.cxx) on made-up files in %TEMP%: no game
// data. Built and run by scripts\patch\Test-EmberPatchNative.ps1 (or the SfxtPatchTest CMake target).
#include <windows.h>

#include <cstdio>
#include <filesystem>
#include <random>
#include <string>
#include <vector>

#include "../Patch.hxx"
#include "../Redirect.hxx"

using namespace sfxt::patch;

namespace {

int g_failed = 0, g_passed = 0;

#define CHECK(cond)                                                              \
	do {                                                                         \
		if (cond) ++g_passed;                                                    \
		else {                                                                   \
			++g_failed;                                                          \
			printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);               \
		}                                                                        \
	} while (0)

std::vector<uint8_t> Bytes(const std::string& s) { return {s.begin(), s.end()}; }

std::vector<uint8_t> Random(size_t n, unsigned seed) {
	std::mt19937 rng(seed);
	std::vector<uint8_t> v(n);
	for (auto& b : v) b = static_cast<uint8_t>(rng());
	return v;
}

std::wstring TempDir(const wchar_t* name) {
	wchar_t tmp[MAX_PATH];
	GetTempPathW(MAX_PATH, tmp);
	std::wstring dir = std::wstring(tmp) + L"sfxt-patch-test-" + std::to_wstring(GetCurrentProcessId()) + L"\\" + name;
	// Empty: Wine hands out small process ids again, so an earlier run's folder of the same id may still be there.
	std::error_code ignored;
	std::filesystem::remove_all(dir, ignored);
	MakeDirectories(dir);
	return dir;
}

void Put(const std::wstring& dir, const std::string& rel, const std::vector<uint8_t>& data) {
	std::wstring p = dir + L"\\" + Widen(rel);
	CHECK(WriteFileAtomic(p, data));
}

std::string Sha(const std::vector<uint8_t>& v) { return Sha256(v.data(), v.size()); }

void TestKeyAndHash() {
	CHECK(Key("patch/CMN/Boot\\Game/const.lua") == "patch\\cmn\\boot\\game\\const.lua");
	CHECK(Key(".\\Resource\\x") == "resource\\x");
	CHECK(Key("\\stream\\A") == "stream\\a");
	CHECK(Sha256("abc", 3) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
	CHECK(Sha256("", 0) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
}

void TestDelta() {
	// A 2-byte change in a large file (the exe patch's shape): the delta is tiny and reproduces the target.
	std::vector<uint8_t> base = Random(3 << 20, 1), target = base;
	target[0x16ba59] = 0xEB;
	target[0x42249d % target.size()] = 0xEB;
	std::vector<uint8_t> d = MakeDelta(base, target), out;
	std::string error;
	CHECK(d.size() < 200);
	CHECK(ApplyDelta(base, d, out, error) && out == target);
	if (!error.empty()) printf("delta: %s (delta %u bytes, out %u)\n", error.c_str(), unsigned(d.size()), unsigned(out.size()));
	// Inserts, deletes, moved blocks and new bytes.
	std::vector<uint8_t> t2(base.begin() + 1000, base.begin() + 500000);
	std::vector<uint8_t> extra = Random(4000, 2);
	t2.insert(t2.begin() + 1234, extra.begin(), extra.end());
	t2.insert(t2.end(), base.begin(), base.begin() + 70000);
	d = MakeDelta(base, t2);
	CHECK(d.size() < 4000 + 2000);
	CHECK(ApplyDelta(base, d, out, error) && out == t2);
	// Edge cases: empty base, empty target, tiny files.
	for (auto [a, b] : {std::pair{std::string(), std::string("hello")}, {std::string("hello"), std::string()}, {std::string("ab"), std::string("ba")}}) {
		d = MakeDelta(Bytes(a), Bytes(b));
		CHECK(ApplyDelta(Bytes(a), d, out, error) && out == Bytes(b));
	}
	// The wrong base is refused, and so is a damaged delta.
	d = MakeDelta(base, target);
	std::vector<uint8_t> other = base;
	other[5] ^= 1;
	CHECK(!ApplyDelta(other, d, out, error));
	std::vector<uint8_t> bad = d;
	bad[bad.size() - 3] ^= 0xFF;
	CHECK(!ApplyDelta(base, bad, out, error));
	CHECK(!ApplyDelta(base, Bytes("nope"), out, error));
}

// A made-up game with three files and its manifest: source "steam" (const.lua different, model absent,
// face.tex elsewhere), target "fix11".
struct Fixture {
	std::wstring game, overlay, reference, package;
	std::vector<uint8_t> constTarget = Bytes("charas = { RYU = { unlock = 'default' } }\n"), constSteam = Bytes("charas = { RYU = { unlock = 'dlc_b' } }\n");
	std::vector<uint8_t> model = Random(100000, 3), face = Random(5000, 4), bac = Random(20000, 5), exe = Random(400000, 6);
	Manifest m;

	Fixture() {
		game = TempDir(L"game");
		overlay = TempDir(L"overlay");
		reference = TempDir(L"reference");
		package = TempDir(L"package");
		Put(game, "patch\\CMN\\boot\\game\\const.lua", constSteam);
		Put(game, "resource\\CMN\\ui\\face_old.tex", face);
		Put(game, "patch\\CMN\\battle\\RYU.bac", bac);
		Put(game, "SFTK.exe", exe);
		Put(reference, "resource\\CMN\\battle\\chara\\MGM\\MGM.obj.emo", model);
		Put(package, "deltas\\const.edl", MakeDelta(constSteam, constTarget));
		const std::string json = R"({"format":1,"id":"test","version":"E1","target":"fix11",
  "sources":[{"id":"steam"},{"id":"fix11"}],
  "executables":[{"sha256":")" + Sha(exe) + R"(","size":400000,"name":"test exe","build":"Steam","supported":true}],
  "files":[
    {"path":"patch\\CMN\\boot\\game\\const.lua","size":)" + std::to_string(constTarget.size()) + R"(,"sha256":")" + Sha(constTarget) + R"(","class":"gameplay",
     "states":{"steam":{"size":)" + std::to_string(constSteam.size()) + R"(,"sha256":")" + Sha(constSteam) + R"("}},
     "delta":{"base":")" + Sha(constSteam) + R"(","file":"deltas/const.edl"}},
    {"path":"patch\\CMN\\battle\\RYU.bac","size":20000,"sha256":")" + Sha(bac) + R"(","class":"gameplay","states":{"steam":"target"}},
    {"path":"resource\\CMN\\ui\\face.tex","size":5000,"sha256":")" + Sha(face) + R"(","class":"content","states":{"steam":"absent"},
     "copy":[{"source":"steam","path":"resource\\CMN\\ui\\face_old.tex"}]},
    {"path":"resource\\CMN\\battle\\chara\\MGM\\MGM.obj.emo","size":100000,"sha256":")" + Sha(model) + R"(","class":"content","states":{"steam":"absent"}}
  ]})";
		Put(package, "manifest.json", Bytes(json));
		std::string error;
		CHECK(ParseManifest(json, m, error));
		if (!error.empty()) printf("manifest: %s\n", error.c_str());
	}
};

void TestManifestAndDetect(Fixture& f) {
	CHECK(f.m.files.size() == 4);
	CHECK(f.m.Find("PATCH/cmn/boot/game/CONST.LUA") != nullptr);
	CHECK(f.m.files[2].copy.size() == 1 && f.m.files[0].deltaFile == "deltas/const.edl");
	std::string error;
	Manifest bad;
	CHECK(!ParseManifest("{\"format\":2,\"files\":[]}", bad, error));
	CHECK(!ParseManifest("not json", bad, error));

	Detection d = Detect(f.game, L"", f.m, false);
	CHECK(d.exeName == "test exe" && d.exeBuild == "Steam" && d.exeSupported);
	CHECK(d.data == "steam");
	CHECK(d.linedUp == 1 && d.files == 4 && d.gameplayFiles == 2 && d.gameplayLinedUp == 1);
	CHECK(d.failing.size() == 3);
	Detection q = Detect(f.game, L"", f.m, true);
	CHECK(q.data == "steam" && q.linedUp == 1);
}

void TestBuild(Fixture& f) {
	std::vector<std::string> log;
	const Logger keep = [&](const std::string& s) { log.push_back(s); };
	// Refused: an overlay inside the game folder, or the game inside the overlay.
	BuildResult r = BuildOverlay(f.game, f.game + L"\\ember", L"", f.package, f.m, true, false, keep);
	CHECK(r.missing == f.m.files.size() && FileSize(f.game + L"\\ember\\overlay.txt") < 0);
	// Without a reference: the copy and the delta work, the new model is missing.
	r = BuildOverlay(f.game, f.overlay, L"", f.package, f.m, true, false, keep);
	CHECK(r.have == 1 && r.copied == 1 && r.patched == 1 && r.missing == 1 && r.fromReference == 0);
	Detection d = Detect(f.game, f.overlay, f.m, false);
	CHECK(d.linedUp == 3 && d.failing.size() == 1 && d.gameplayLinedUp == 2);
	// With the reference: everything lines up; a second build keeps what is there.
	r = BuildOverlay(f.game, f.overlay, f.reference, f.package, f.m, true, false, keep);
	CHECK(r.fromReference == 1 && r.missing == 0 && r.kept == 2);
	d = Detect(f.game, f.overlay, f.m, false);
	CHECK(d.linedUp == 4 && d.failing.empty());
	CHECK(ReadOverlayIndex(f.overlay).size() == 3);
	// The fingerprint follows the overlay: the patched game's equals the reference's own.
	const std::string patched = Fingerprint(f.m, OverlayResolver(f.game, f.overlay));
	const std::string bare = Fingerprint(f.m, OverlayResolver(f.game, L""));
	CHECK(patched.rfind("patch=test-E1;gameplay=", 0) == 0 && patched != bare);
	Put(f.reference, "patch\\CMN\\boot\\game\\const.lua", f.constTarget);
	Put(f.reference, "patch\\CMN\\battle\\RYU.bac", f.bac);
	Put(f.reference, "resource\\CMN\\ui\\face.tex", f.face);
	CHECK(Fingerprint(f.m, OverlayResolver(f.reference, L"")) == patched);
	// A damaged overlay file is noticed and rebuilt.
	Put(f.overlay, "patch\\CMN\\boot\\game\\const.lua", Bytes("charas = { RYU = { unlock = 'evil!!!' } }\n"));
	CHECK(!Detect(f.game, f.overlay, f.m, false).failing.empty());
	r = BuildOverlay(f.game, f.overlay, f.reference, f.package, f.m, true, false, keep);
	CHECK(r.patched == 1 && Detect(f.game, f.overlay, f.m, false).failing.empty());
	// The launcher's quick rebuild keeps the overlay by size, but a gameplay file is always hashed.
	r = BuildOverlay(f.game, f.overlay, f.reference, f.package, f.m, true, true, keep);
	CHECK(r.kept == 3 && r.missing == 0);
	Put(f.overlay, "patch\\CMN\\boot\\game\\const.lua", Bytes("charas = { RYU = { unlock = 'evil!!!' } }\n"));
	r = BuildOverlay(f.game, f.overlay, f.reference, f.package, f.m, true, true, keep);
	CHECK(r.patched == 1 && r.kept == 2 && Detect(f.game, f.overlay, f.m, false).failing.empty());
	// The game folder was never written: its files are as the fixture made them.
	CHECK(Sha256File(f.game + L"\\patch\\CMN\\boot\\game\\const.lua") == Sha(f.constSteam));
	CHECK(FileSize(f.game + L"\\resource\\CMN\\ui\\face.tex") < 0);
}

void TestRedirect(Fixture& f) {
	const std::wstring served[] = {L"patch\\CMN\\boot\\game\\const.lua", L"resource/CMN/ui/face.tex"};
	SetRedirect(f.game, f.overlay, served, 2);
	CHECK(Redirected(f.game + L"\\PATCH\\cmn\\BOOT\\game\\const.lua") == f.overlay + L"\\patch\\CMN\\boot\\game\\const.lua");
	CHECK(Redirected(f.game + L"\\patch/CMN/boot/game/./const.lua") == f.overlay + L"\\patch\\CMN\\boot\\game\\const.lua");
	CHECK(Redirected(f.game + L"\\resource\\CMN\\ui\\face.tex") == f.overlay + L"\\resource\\CMN\\ui\\face.tex");
	CHECK(Redirected(f.game + L"\\patch\\CMN\\battle\\RYU.bac").empty());
	CHECK(Redirected(f.game + L"\\patch\\CMN\\boot\\game\\*.lua").empty());
	CHECK(Redirected(L"C:\\elsewhere\\patch\\CMN\\boot\\game\\const.lua").empty());
	wchar_t cwd[MAX_PATH];
	GetCurrentDirectoryW(MAX_PATH, cwd);
	SetCurrentDirectoryW(f.game.c_str()); // the game opens relative paths from its folder
	CHECK(Redirected(L"patch\\CMN\\boot\\game\\const.lua") == f.overlay + L"\\patch\\CMN\\boot\\game\\const.lua");
	SetCurrentDirectoryW(cwd);
	// The sidecar's fingerprint reads the game's paths: with the index set but no hooks live (a failed commit),
	// it is the game folder's own data, not the overlay's the game could not see.
	const std::string fingerprint = DataFingerprint(f.package + L"\\manifest.json", f.game);
	CHECK(!fingerprint.empty() && fingerprint == Fingerprint(f.m, OverlayResolver(f.game, L"")));
	CHECK(fingerprint != Fingerprint(f.m, OverlayResolver(f.game, f.overlay)));
	ClearRedirect();
	CHECK(Redirected(f.game + L"\\patch\\CMN\\boot\\game\\const.lua").empty());
}

// Two releases of the target (E2): v1.2 is the target, v1.1 an outdated source whose effect file has another
// same-size version (CMG.vfx.bvs) and lacks a new one (MGM.vfx.emz); both are "hashed". Steam has neither.
void TestReleases() {
	const std::vector<uint8_t> vfx12 = Random(3000, 7), vfx11 = Random(3000, 8), mgm = Random(2000, 9), ui = Random(1000, 10);
	const std::wstring v12 = TempDir(L"v12"), v11 = TempDir(L"v11"), mixed = TempDir(L"mixed"), swapped = TempDir(L"swapped"),
	                   steam = TempDir(L"steam"), package = TempDir(L"package12"), overlay = TempDir(L"overlay12");
	const char* bvs = "resource\\CMN\\battle\\chara\\CMG\\CMG.vfx.bvs";
	const char* emz = "patch\\CMN\\battle\\chara\\MGM\\MGM.vfx.emz";
	const char* tex = "resource\\CMN\\ui\\face.tex";
	for (const std::wstring& d : {v12, v11, mixed, swapped}) Put(d, tex, ui);
	Put(v12, bvs, vfx12);
	Put(v12, emz, mgm);
	Put(v11, bvs, vfx11);
	Put(mixed, bvs, vfx12);          // v1.2's bvs, v1.1's lack of the Mega Man file
	Put(swapped, bvs, vfx11);        // every size v1.2's, one file v1.1's bytes
	Put(swapped, emz, mgm);
	const std::string json = R"({"format":1,"id":"test","version":"E2","target":"fix12",
  "sources":[{"id":"steam","name":"the Steam game"},{"id":"fix11","name":"Complete PC Fix v1.1","outdated":true},{"id":"fix12","name":"Complete PC Fix v1.2"}],
  "files":[
    {"path":"patch\\CMN\\battle\\chara\\MGM\\MGM.vfx.emz","size":2000,"sha256":")" + Sha(mgm) + R"(","class":"content","hashed":true,"states":{"fix11":"absent","steam":"absent"}},
    {"path":"resource\\CMN\\battle\\chara\\CMG\\CMG.vfx.bvs","size":3000,"sha256":")" + Sha(vfx12) + R"(","class":"content","hashed":true,
     "states":{"fix11":{"size":3000,"sha256":")" + Sha(vfx11) + R"("},"steam":"absent"}},
    {"path":"resource\\CMN\\ui\\face.tex","size":1000,"sha256":")" + Sha(ui) + R"(","class":"content","states":{"fix11":"target","steam":"absent"}}
  ]})";
	Put(package, "manifest.json", Bytes(json));
	Manifest m;
	std::string error;
	CHECK(ParseManifest(json, m, error));
	CHECK(m.files[0].hashed && m.files[1].hashed && !m.files[2].hashed);
	CHECK(m.Name("fix11") == "Complete PC Fix v1.1" && m.Name("cp12") == "cp12" && m.Outdated("fix11") && !m.Outdated("fix12"));
	// The quick check hashes a hashed file even where no state shares its size: v1.1 is named, never the target.
	CHECK(Detect(v12, L"", m, true).data == "fix12");
	const Detection d11 = Detect(v11, L"", m, true);
	CHECK(d11.data == "fix11" && d11.linedUp == 1 && d11.failing.size() == 2);
	CHECK(Detect(swapped, L"", m, true).failing.size() == 1);
	// Which release a folder holds.
	CHECK(Release(m, FolderResolver(v12)) == "fix12");
	CHECK(Release(m, FolderResolver(v11)) == "fix11");
	CHECK(Release(m, FolderResolver(mixed)).empty() && Release(m, FolderResolver(swapped)).empty());
	CHECK(Release(m, FolderResolver(steam)) == "steam");
	// The fingerprint tells v1.1 from v1.2 by the bytes of a same-size file, not only by sizes.
	const std::string f12 = Fingerprint(m, FolderResolver(v12)), f11 = Fingerprint(m, FolderResolver(v11));
	CHECK(f12 != f11 && Fingerprint(m, FolderResolver(swapped)) != f12);
	CHECK(f12.substr(0, f12.find(";content=")) == f11.substr(0, f11.find(";content="))); // gameplay= the same
	// What the launcher and the room say.
	CHECK(OutdatedNote(m, "fix11") == "Complete PC Fix v1.1 found: Ember needs v1.2 (get it from the Community Fix links); online rooms are closed to v1.1");
	// A remembered reference is forgotten only when it holds v1.1's data: never for v1.2, Steam or a folder that is gone.
	CHECK(StaleReferenceNote(m, v11) == "Your --patch-reference folder (" + Narrow(v11) + ") has Complete PC Fix v1.1 data. Ember needs "
	                                    "v1.2: start SFxT Ember once with --patch-reference <a Complete PC Fix v1.2 folder>");
	CHECK(StaleReferenceNote(m, v12).empty() && StaleReferenceNote(m, steam).empty());
	CHECK(StaleReferenceNote(m, v12 + L"\\gone").empty());
	CHECK(UpdateNote(m, "fix11") == "This game is Complete PC Fix v1.1: update it to v1.2");
	CHECK(GameDataNames(package + L"\\manifest.json", v11).update == "This game is Complete PC Fix v1.1: update it to v1.2");
	const DataNames n12 = GameDataNames(package + L"\\manifest.json", v12);
	CHECK(n12.target == "Complete PC Fix v1.2" && n12.update.empty());
	CHECK(GameDataNames(package + L"\\nothing.json", v12).target.empty());
	// Never an overlay across releases: a v1.1 reference lends nothing (logged), a v1.2 one lines a Steam game up.
	std::vector<std::string> log;
	const Logger keep = [&](const std::string& s) { log.push_back(s); };
	BuildResult r = BuildOverlay(steam, overlay, v11, package, m, true, false, keep);
	CHECK(r.fromReference == 0 && r.missing == 3);
	CHECK(!log.empty() && log[0] == "reference folder " + Narrow(v11) + " holds Complete PC Fix v1.1 data, not Complete PC Fix v1.2: ignored");
	r = BuildOverlay(steam, overlay, v12, package, m, true, false, keep);
	CHECK(r.fromReference == 3 && r.missing == 0 && Release(m, OverlayResolver(steam, overlay)) == "fix12");
}

} // namespace

int main() {
	setvbuf(stdout, nullptr, _IONBF, 0);
	puts("key and hash");
	TestKeyAndHash();
	puts("delta");
	TestDelta();
	puts("manifest and detect");
	Fixture f;
	TestManifestAndDetect(f);
	puts("build");
	TestBuild(f);
	puts("redirect");
	TestRedirect(f);
	puts("releases");
	TestReleases();
	printf("%d passed, %d failed\n", g_passed, g_failed);
	return g_failed ? 1 : 0;
}
