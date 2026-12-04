// Drop-in start (package DROPIN): the parts of it that need no game and no loader, so the unit test links them alone.
//
// In the portable layout the game folder holds Ember's xlive.dll and an ember.ini beside it that names the Ember folder
// (the release zip: SfxtSidecar.dll, GGPO.dll, ...). SFTK.exe is started as is; xlive.dll's DllMain
// points the exe's entry point at a stub of its own (DropIn.hxx), and the stub, once every DLL's DllMain has run and
// before any game code, applies the launcher's environment and loads the sidecar from that folder.
//
// ember.ini, UTF-8 or ANSI, KEY=VALUE lines; '#' or ';' starts a comment, [sections] and blank lines are skipped, keys
// are case-insensitive:
//   EmberDir=..\SFxT Ember   the Ember folder, relative to ember.ini's folder (the game folder) or absolute; required
//   Portable=1               1 (default): SFXT_DATA_DIR defaults to <EmberDir>\data; 0: the usual %APPDATA%\sfxt
//   Enabled=1                1 (default): load the sidecar; 0: the game on Ember's plain xlive.dll, no sidecar
#pragma once

#include "../include/EmberSidecar.hxx"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace xlive::dropin {

constexpr const wchar_t* kIniFile = L"ember.ini";
constexpr const wchar_t* kSidecarFile = sidecar::kFile;
constexpr const wchar_t* kEnvFile = L"sfxt.env";
constexpr const wchar_t* kDataFolder = L"data";
// The launcher sets it for the game it starts (BUILD_PLAN I11): its sidecar is injected, so ember.ini is not read.
constexpr const wchar_t* kLaunchedVar = L"SFXT_LAUNCHED";

struct Config {
	std::wstring emberDir;            // as written; empty when ember.ini has none
	bool portable = true;
	bool enabled = true;
	std::vector<std::string> notes;   // what was not understood, one line each, for the log
};

// ember.ini's text (a UTF-8 BOM is skipped). Values are taken as UTF-8, else as the ANSI code page.
Config ParseIni(const std::string& text);

// EmberDir made absolute against iniDir (the folder of ember.ini) and normalised ("..", "." and doubled slashes
// folded; no trailing slash). Empty when value is.
std::wstring ResolveEmberDir(const std::wstring& iniDir, const std::wstring& value);

// The launcher's sfxt.env rule (Launcher.cxx ReadEnvFile): KEY=VALUE lines; a '#' first or an empty key is skipped.
std::vector<std::pair<std::wstring, std::wstring>> ParseEnvFile(const std::string& text);

using EnvLookup = std::function<bool(const std::wstring& name, std::wstring& value)>;

// What the stub sets, in order, given the process's environment (lookup) and the Ember folder's sfxt.env text. As the
// launcher: sfxt.env first (it may name the data dir); then, each only when still unset, SFXT_DATA_DIR =
// <emberDir>\data (Portable=1), SFXT_FAST_BOOT=1; then PATH with emberDir first. No Steam app id: the
// Community exe imports no Steam API, and the Steam copy is not supported (Kate, 2026-12-04).
std::vector<std::pair<std::wstring, std::wstring>> PlanEnvironment(const Config& config, const std::wstring& emberDir,
	const std::string& envFileText, const EnvLookup& lookup);

// The bytes a 5-byte JMP rel32 from `at` to `to` is (E9 + displacement), as the entry-point redirect writes them.
std::vector<uint8_t> JumpBytes(uintptr_t at, uintptr_t to);
constexpr size_t kJumpSize = 5;

// True when the PE image at `base` (a loaded module) imports a module whose file name is `name` (case-insensitive;
// a full path in the import table, as the launcher's redirect writes, compares by its file name).
bool ImageImports(const void* base, const char* name);

// The entry point of the loaded PE image at `base`, or 0 when it has none.
uintptr_t ImageEntryPoint(const void* base);

// The code bytes at `at` swapped for a JMP to `to`, the originals kept: the page is opened for writing, written and
// put back, and the instruction cache flushed. Restore writes the originals back the same way.
struct CodePatch {
	uint8_t* at = nullptr;
	uint8_t saved[kJumpSize] = {};
	bool active = false;
};
bool WriteJump(uint8_t* at, const void* to, CodePatch& patch);
bool Restore(CodePatch& patch);

// UTF-8 for the log.
std::string Narrow(const std::wstring& text);

} // namespace xlive::dropin
