#pragma once
// Ember SFxT Patch (docs/design/patch/EMBER_PATCH.md): line a player's game data up with the patch target
// without writing into the game folder. The manifest (patch\manifest.json) lists the target's files by path,
// size and SHA-256; an overlay folder holds the target files this install lacks, built only from the
// player's own files (copies, Ember deltas) or a reference folder the player points at, and the sidecar
// serves it in place of the game's files (Redirect.hxx). Shared by the launcher, SfxtPatch.exe and the
// sidecar; no game code here.
#include <windows.h>

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace sfxt::patch {

// A path as a key: relative to the game folder, backslashes, lower case (Windows and Proton open files
// case-insensitively, and the game mixes / and \).
std::string Key(const std::string& path);
std::wstring Widen(const std::string& utf8);
std::string Narrow(const std::wstring& wide);

// SHA-256 of a file / of bytes, lower-case hex ("" when the file cannot be read).
std::string Sha256File(const std::wstring& path);
std::string Sha256(const void* data, size_t size);
bool ReadFile(const std::wstring& path, std::vector<uint8_t>& out);
bool WriteFileAtomic(const std::wstring& path, const std::vector<uint8_t>& data); // via <path>.tmp, then rename
bool MakeDirectories(const std::wstring& dir);
int64_t FileSize(const std::wstring& path); // -1 when missing

// Ember delta ("EDL1"): base size + SHA-256, target size + SHA-256, then COPY(base offset, length) and
// ADD(bytes) ops. Apply checks both hashes, so a delta never yields anything but the target from the one
// base it was made for. It carries only the bytes the base does not have.
std::vector<uint8_t> MakeDelta(const std::vector<uint8_t>& base, const std::vector<uint8_t>& target);
bool ApplyDelta(const std::vector<uint8_t>& base, const std::vector<uint8_t>& delta, std::vector<uint8_t>& target, std::string& error);

struct State {        // a source's state of one file
	enum Kind { Target, Absent, Other } kind = Absent;
	int64_t size = -1;
	std::string sha256;
};
struct CopyFrom {     // the target bytes exist in a source at another path
	std::string source, path;
};
struct File {
	std::string path, sha256, cls; // cls: gameplay, content, media
	int64_t size = 0;
	std::map<std::string, State> states;
	std::vector<CopyFrom> copy;
	std::string deltaBase, deltaFile, deltaBasePath; // optional: the base's sha256, the delta in the package, the
	                                                // base's path in the game when it is not this file's
};
struct Exe {
	std::string sha256, name, build;
	int64_t size = 0;
	bool supported = false;
};
struct ExePatch {
	std::string from, to, delta, purpose;
};
struct Manifest {
	std::string id, version, title, target;
	std::vector<std::string> sources;
	std::vector<Exe> executables;
	std::vector<ExePatch> exePatches;
	std::vector<File> files;
	std::map<std::string, size_t> index; // Key(path) -> files[i]
	const File* Find(const std::string& path) const;
	const Exe* FindExe(const std::string& sha256) const;
};
bool LoadManifest(const std::wstring& path, Manifest& out, std::string& error);
bool ParseManifest(const std::string& json, Manifest& out, std::string& error);

// The overlay's file list (overlay.txt: one relative path per line, '#' comments).
std::vector<std::string> ReadOverlayIndex(const std::wstring& overlay);
bool WriteOverlayIndex(const std::wstring& overlay, const Manifest& m, const std::vector<std::string>& paths);

using Logger = std::function<void(const std::string&)>;

struct Detection {
	std::string exeSha, exeName, exeBuild; // exeName "unknown" when not listed
	bool exeSupported = false;
	std::string data;                      // the source (or target) every file matches, else "unknown (closest ...)"
	std::map<std::string, size_t> scores;  // files in each source's state
	size_t files = 0, linedUp = 0;         // linedUp: as the game reads them, with the overlay
	size_t gameplayFiles = 0, gameplayLinedUp = 0;
	std::vector<std::string> failing;      // not the target (media files excluded)
};
// quick: content and media files by size when the size settles it; gameplay files always by hash.
Detection Detect(const std::wstring& game, const std::wstring& overlay, const Manifest& m, bool quick);

struct BuildResult {
	size_t have = 0, kept = 0, copied = 0, patched = 0, fromReference = 0, missing = 0;
	std::vector<std::string> missingPaths;
};
// Fills the overlay with every target file (media too unless skipMedia) the game does not already have:
// a matching overlay file is kept, else a copy recipe from the player's own install, else a package delta
// against the player's file, else the reference folder (any folder holding target files, e.g. the player's
// own Complete Edition copy). Every file is hash-checked before it goes in. Refuses an overlay inside the game
// folder. Never writes to the game folder or the reference.
BuildResult BuildOverlay(const std::wstring& game, const std::wstring& overlay, const std::wstring& reference,
                         const std::wstring& package, const Manifest& m, bool skipMedia, const Logger& log);

// Opt-in exe delta (manifest exePatches): SFTK.exe from a listed source hash to its target, with
// SFTK.exe.ember-backup kept beside it (the original, hash-checked) and restore putting it back.
bool PatchExe(const std::wstring& game, const std::wstring& package, const Manifest& m, const Logger& log);
bool RestoreExe(const std::wstring& game, const Manifest& m, const Logger& log);

// The netplay fingerprint of the game data: "patch=<id>-<version>;gameplay=<FNV of every gameplay file's
// path and bytes>;content=<FNV of every content file's path and size>", each file read where effective()
// says the game reads it (the overlay's copy or the game's). Media files are left out.
std::string Fingerprint(const Manifest& m, const std::function<std::wstring(const std::string&)>& effective);
// effective() for a game folder and an overlay folder (its overlay.txt).
std::function<std::wstring(const std::string&)> OverlayResolver(const std::wstring& game, const std::wstring& overlay);

// The game folder's path, the overlay's, and whether a full path lies inside a folder (case-insensitive).
bool Inside(const std::wstring& folder, const std::wstring& path);

} // namespace sfxt::patch
