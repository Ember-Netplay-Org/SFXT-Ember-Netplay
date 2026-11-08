// SfxtPatch.exe: the Ember SFxT Patch from a command line (Windows, or Proton/Wine on the Steam Deck).
// Reads the manifest beside it (patch\manifest.json), never writes into the game folder except for the opt-in
// exe-patch / exe-restore commands.
//
//   SfxtPatch detect  [--game <dir>] [--overlay <dir>] [--full] [--json]   which version, what differs
//   SfxtPatch build   [--game <dir>] [--overlay <dir>] [--reference <dir>] [--with-media]
//   SfxtPatch verify  [--game <dir>] [--overlay <dir>]                     every file by hash; exit 0 = lined up
//   SfxtPatch fingerprint [--game <dir>] [--overlay <dir>]                  the netplay fingerprint the sidecar sends
//   SfxtPatch exe-patch | exe-restore [--game <dir>]                        opt-in, with a verified backup
//   SfxtPatch make-delta <base> <target> <out> | apply-delta <base> <delta> <out>
//
// --game defaults to the folder of an SFTK.exe beside this tool or in the current folder; --overlay to
// <this tool's folder>\patch\overlay; --package (manifest + deltas) to <this tool's folder>\patch.
#include <windows.h>

#include <cstdio>
#include <string>
#include <vector>

#include "Patch.hxx"

using namespace sfxt::patch;

namespace {

std::wstring Dir(const std::wstring& path) { return path.substr(0, path.find_last_of(L"\\/")); }

std::wstring SelfDir() {
	wchar_t self[MAX_PATH];
	GetModuleFileNameW(nullptr, self, MAX_PATH);
	return Dir(self);
}

void Out(const std::string& line) {
	fputs(line.c_str(), stdout);
	fputc('\n', stdout);
	fflush(stdout);
}

std::string JsonString(const std::string& s) {
	std::string o = "\"";
	for (char c : s) {
		if (c == '"' || c == '\\') o += '\\';
		o += c;
	}
	return o + "\"";
}

int Usage() {
	Out("usage: SfxtPatch detect|build|verify|fingerprint|exe-patch|exe-restore [--game <dir>] [--overlay <dir>] [--package <dir>]");
	Out("                 [--reference <dir>] [--with-media] [--full] [--json]");
	Out("       SfxtPatch make-delta <base> <target> <out> | apply-delta <base> <delta> <out>");
	return 2;
}

} // namespace

int wmain(int argc, wchar_t** argv) {
	if (argc < 2) return Usage();
	const std::wstring command = argv[1];
	if (command == L"make-delta" || command == L"apply-delta") {
		if (argc != 5) return Usage();
		std::vector<uint8_t> a, b, out;
		if (!ReadFile(argv[2], a) || !ReadFile(argv[3], b)) return Out("cannot read the inputs"), 1;
		std::string error;
		if (command == L"make-delta") out = MakeDelta(a, b);
		else if (!ApplyDelta(a, b, out, error)) return Out("apply-delta: " + error), 1;
		if (!WriteFileAtomic(argv[4], out)) return Out("cannot write " + Narrow(argv[4])), 1;
		Out(Narrow(argv[4]) + ": " + std::to_string(out.size()) + " bytes");
		return 0;
	}

	std::wstring game, overlay, package = SelfDir() + L"\\patch", reference;
	bool full = false, json = false, media = false;
	for (int i = 2; i < argc; ++i) {
		const std::wstring a = argv[i];
		auto value = [&]() -> std::wstring { return i + 1 < argc ? argv[++i] : L""; };
		if (a == L"--game") game = value();
		else if (a == L"--overlay") overlay = value();
		else if (a == L"--package") package = value();
		else if (a == L"--reference") reference = value();
		else if (a == L"--full") full = true;
		else if (a == L"--json") json = true;
		else if (a == L"--with-media") media = true;
		else return Usage();
	}
	if (overlay.empty()) overlay = package + L"\\overlay";
	if (game.empty()) {
		for (const std::wstring& guess : {SelfDir(), std::wstring(L".")})
			if (FileSize(guess + L"\\SFTK.exe") >= 0) game = guess;
	}
	if (game.empty() || FileSize(game + L"\\SFTK.exe") < 0) return Out("no SFTK.exe: pass --game <the game's folder>"), 2;

	Manifest m;
	std::string error;
	if (!LoadManifest(package + L"\\manifest.json", m, error)) return Out("manifest: " + error), 2;
	const Logger log = [](const std::string& s) { Out(s); };

	if (command == L"fingerprint") return Out(Fingerprint(m, OverlayResolver(game, overlay))), 0;
	if (command == L"exe-patch") return PatchExe(game, package, m, log) ? 0 : 1;
	if (command == L"exe-restore") return RestoreExe(game, m, log) ? 0 : 1;
	if (command == L"build") {
		if (reference.empty()) { // the one a previous build was given, if any
			std::vector<uint8_t> saved;
			if (ReadFile(package + L"\\reference.txt", saved)) reference = Widen(std::string(saved.begin(), saved.end()));
			while (!reference.empty() && (reference.back() == L'\n' || reference.back() == L'\r')) reference.pop_back();
		} else {
			const std::string r = Narrow(reference) + "\n";
			WriteFileAtomic(package + L"\\reference.txt", std::vector<uint8_t>(r.begin(), r.end()));
		}
		const BuildResult r = BuildOverlay(game, overlay, reference, package, m, !media, log);
		Out("overlay " + Narrow(overlay) + ": game has " + std::to_string(r.have) + ", kept " + std::to_string(r.kept) + ", copied " +
		    std::to_string(r.copied) + ", patched " + std::to_string(r.patched) + ", from reference " + std::to_string(r.fromReference) +
		    ", missing " + std::to_string(r.missing));
		for (size_t i = 0; i < r.missingPaths.size() && i < 20; ++i) Out("  missing " + r.missingPaths[i]);
		if (r.missingPaths.size() > 20) Out("  ... and " + std::to_string(r.missingPaths.size() - 20) + " more (they need --reference <a Complete Edition v1.1 folder>)");
		full = false; // then report as detect does
	}
	const Detection d = Detect(game, overlay, m, !(full || command == L"verify"));
	const bool ok = d.failing.empty();
	if (json) {
		std::string s = "{\"exe\":" + JsonString(d.exeSha) + ",\"exeName\":" + JsonString(d.exeName) + ",\"build\":" + JsonString(d.exeBuild) +
		                ",\"data\":" + JsonString(d.data) + ",\"patch\":" + JsonString(m.id + " " + m.version) + ",\"files\":" + std::to_string(d.files) +
		                ",\"linedUp\":" + std::to_string(d.linedUp) + ",\"gameplayFiles\":" + std::to_string(d.gameplayFiles) +
		                ",\"gameplayLinedUp\":" + std::to_string(d.gameplayLinedUp) + ",\"ok\":" + (ok ? "true" : "false") + ",\"scores\":{";
		bool first = true;
		for (const auto& [name, n] : d.scores) s += (first ? "" : ",") + JsonString(name) + ":" + std::to_string(n), first = false;
		s += "},\"failing\":[";
		for (size_t i = 0; i < d.failing.size(); ++i) s += (i ? "," : "") + JsonString(d.failing[i]);
		Out(s + "]}");
	} else {
		Out("game     " + Narrow(game));
		Out("SFTK.exe " + d.exeSha.substr(0, 16) + " " + d.exeName + (d.exeBuild.empty() ? "" : " [" + d.exeBuild + " build]") +
		    (d.exeSupported ? "" : " (not supported by Ember)"));
		Out("data     " + d.data);
		Out("patch    " + m.id + " " + m.version + ": " + std::to_string(d.linedUp) + "/" + std::to_string(d.files) + " files lined up (gameplay " +
		    std::to_string(d.gameplayLinedUp) + "/" + std::to_string(d.gameplayFiles) + ")" + (ok ? ", ready" : ""));
		for (size_t i = 0; i < d.failing.size() && i < 10; ++i) Out("  differs " + d.failing[i]);
		if (d.failing.size() > 10) Out("  ... " + std::to_string(d.failing.size() - 10) + " more");
	}
	return ok && d.exeSupported ? 0 : 1;
}
