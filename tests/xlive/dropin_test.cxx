// SfxtXliveDropIn: the drop-in start's parts that need no game (src/xlive/dll/DropInCore.hxx): ember.ini, the folder it
// names, sfxt.env, the environment the start sets, the import check, and the 5-byte entry-point patch on a function of
// this test.
#include "DropInCore.hxx"
#include "OneGame.hxx"
#include "test_support.hxx"

#include <windows.h>

#include <cstring>
#include <cwctype>
#include <map>
#include <string>

using namespace xlive::dropin;

namespace {

std::string N(const std::wstring& s) { return Narrow(s); }

using Plan = std::vector<std::pair<std::wstring, std::wstring>>;

std::wstring Value(const Plan& plan, const std::wstring& name) {
	std::wstring out = L"(none)";
	for (const auto& [k, v] : plan)
		if (k == name) out = v;
	return out;
}

size_t Count(const Plan& plan, const std::wstring& name) {
	size_t n = 0;
	for (const auto& entry : plan) n += entry.first == name;
	return n;
}

EnvLookup Env(std::map<std::wstring, std::wstring> vars) {
	return [vars](const std::wstring& name, std::wstring& value) {
		const auto it = vars.find(name);
		if (it == vars.end()) return false;
		value = it->second;
		return true;
	};
}

void TestIni() {
	Config c = ParseIni("EmberDir=..\\SFxT Ember\r\n");
	CHECK_EQ(N(c.emberDir), std::string("..\\SFxT Ember"));
	CHECK(c.portable);
	CHECK(c.enabled);
	CHECK(c.notes.empty());

	// A BOM, comments, a section, spaces, quotes, other casing, a UTF-8 name.
	c = ParseIni("\xEF\xBB\xBF# made by Install-DropIn.ps1\n[ember]\n  emberdir = \"D:\\Games\\Ember \xC3\xA9\" \n; off\nPortable=0\nENABLED = no\n");
	CHECK_EQ(N(c.emberDir), std::string("D:\\Games\\Ember \xC3\xA9"));
	CHECK(!c.portable);
	CHECK(!c.enabled);
	CHECK(c.notes.empty());

	// What it does not understand is noted, and the defaults stay.
	c = ParseIni("Portable=maybe\nColour=red\njust text\n");
	CHECK(c.emberDir.empty());
	CHECK(c.portable);
	CHECK_EQ(c.notes.size(), size_t{3});
	CHECK(c.notes[0].find("line 1") != std::string::npos);
	CHECK(c.notes[1].find("unknown key colour") != std::string::npos);
	CHECK(c.notes[2].find("no '='") != std::string::npos);

	CHECK(ParseIni("").emberDir.empty());
}

void TestResolve() {
	const std::wstring game = L"F:\\Games\\SFxT\\Street Fighter X Tekken";
	CHECK_EQ(N(ResolveEmberDir(game, L"..\\SFxT Ember")), std::string("F:\\Games\\SFxT\\SFxT Ember"));
	CHECK_EQ(N(ResolveEmberDir(game, L"../SFxT Ember/")), std::string("F:\\Games\\SFxT\\SFxT Ember"));
	CHECK_EQ(N(ResolveEmberDir(game, L".\\ember\\.\\x\\..")), std::string("F:\\Games\\SFxT\\Street Fighter X Tekken\\ember"));
	CHECK_EQ(N(ResolveEmberDir(game, L"D:\\Ember\\")), std::string("D:\\Ember"));
	CHECK_EQ(N(ResolveEmberDir(game, L"\\\\nas\\games\\Ember")), std::string("\\\\nas\\games\\Ember"));
	CHECK_EQ(N(ResolveEmberDir(L"F:\\Game", L"..\\..\\..")), std::string("F:\\"));
	CHECK(ResolveEmberDir(game, L"").empty());
}

void TestEnvFile() {
	const auto vars = ParseEnvFile("# a comment\r\nSFXT_FAST_BOOT=0\r\n=x\r\nnoequals\r\nSFXT_NAME=a=b\r\nEMPTY=\n");
	CHECK_EQ(vars.size(), size_t{3});
	CHECK_EQ(N(vars[0].first), std::string("SFXT_FAST_BOOT"));
	CHECK_EQ(N(vars[0].second), std::string("0"));
	CHECK_EQ(N(vars[1].second), std::string("a=b"));
	CHECK_EQ(N(vars[2].first), std::string("EMPTY"));
	CHECK(vars[2].second.empty());
}

void TestPlan() {
	const std::wstring ember = L"F:\\R\\SFxT Ember";
	Config portable;

	// Nothing set: every default, PATH last with the Ember folder first.
	Plan plan = PlanEnvironment(portable, ember, "", Env({{L"PATH", L"C:\\Windows"}}));
	CHECK_EQ(N(Value(plan, L"SFXT_DATA_DIR")), std::string("F:\\R\\SFxT Ember\\data"));
	CHECK_EQ(N(Value(plan, L"SFXT_FAST_BOOT")), std::string("1"));
	CHECK_EQ(N(Value(plan, L"SteamAppId")), std::string("209120"));
	CHECK_EQ(N(Value(plan, L"SteamGameId")), std::string("209120"));
	CHECK_EQ(N(plan.back().first), std::string("PATH"));
	CHECK_EQ(N(plan.back().second), std::string("F:\\R\\SFxT Ember;C:\\Windows"));

	// sfxt.env first, and what it sets is not defaulted over; the process's own values are kept too.
	plan = PlanEnvironment(portable, ember, "SFXT_DATA_DIR=D:\\data\nSFXT_FAST_BOOT=0\nPATH=D:\\tools\n",
		Env({{L"PATH", L"C:\\Windows"}, {L"SteamAppId", L"1"}}));
	CHECK_EQ(N(plan[0].first), std::string("SFXT_DATA_DIR"));
	CHECK_EQ(N(Value(plan, L"SFXT_DATA_DIR")), std::string("D:\\data"));
	CHECK_EQ(Count(plan, L"SFXT_DATA_DIR"), size_t{1});
	CHECK_EQ(N(Value(plan, L"SFXT_FAST_BOOT")), std::string("0"));
	CHECK_EQ(Count(plan, L"SFXT_FAST_BOOT"), size_t{1});
	CHECK_EQ(N(Value(plan, L"SteamAppId")), std::string("(none)"));   // Steam started it
	CHECK_EQ(N(plan.back().second), std::string("F:\\R\\SFxT Ember;D:\\tools"));

	// A data dir from the user's environment wins over Portable; Portable=0 leaves %APPDATA%\sfxt.
	plan = PlanEnvironment(portable, ember, "", Env({{L"SFXT_DATA_DIR", L"E:\\run"}}));
	CHECK_EQ(N(Value(plan, L"SFXT_DATA_DIR")), std::string("(none)"));
	CHECK_EQ(N(plan.back().second), std::string("F:\\R\\SFxT Ember"));   // no PATH at all: the folder alone
	Config appdata;
	appdata.portable = false;
	plan = PlanEnvironment(appdata, ember, "", Env({}));
	CHECK_EQ(N(Value(plan, L"SFXT_DATA_DIR")), std::string("(none)"));
	CHECK_EQ(N(Value(plan, L"SFXT_FAST_BOOT")), std::string("1"));
}

// Stand-ins for the exe's entry point: each long enough for the 5-byte jump (mov eax, imm32; ret).
__declspec(noinline) int __cdecl EntryStandIn() { return 0x11111111; }
__declspec(noinline) int __cdecl StubStandIn() { return 0x22222222; }

void TestPatch() {
	const std::vector<uint8_t> jump = JumpBytes(0x401000, 0x10002000);
	CHECK_EQ(jump.size(), kJumpSize);
	CHECK_EQ(jump[0], uint8_t{0xE9});
	int32_t rel;
	std::memcpy(&rel, &jump[1], sizeof rel);
	CHECK_EQ(rel, int32_t(0x10002000 - 0x401005));

	int(__cdecl* volatile entry)() = EntryStandIn;
	auto* at = reinterpret_cast<uint8_t*>(entry);
	uint8_t before[kJumpSize];
	std::memcpy(before, at, kJumpSize);
	CodePatch patch;
	CHECK(WriteJump(at, reinterpret_cast<const void*>(&StubStandIn), patch));
	CHECK(patch.active);
	CHECK(!WriteJump(at, reinterpret_cast<const void*>(&StubStandIn), patch));   // once
	CHECK_EQ(entry(), 0x22222222);
	CHECK(Restore(patch));
	CHECK(!patch.active);
	CHECK(!std::memcmp(before, at, kJumpSize));
	CHECK_EQ(entry(), 0x11111111);
	CHECK(Restore(patch));   // nothing left to put back
}

void TestImage() {
	const HMODULE self = GetModuleHandleW(nullptr);
	CHECK(ImageImports(self, "KERNEL32.dll"));
	CHECK(ImageImports(self, "kernel32.DLL"));
	CHECK(!ImageImports(self, "xlive.dll"));
	CHECK(!ImageImports(nullptr, "kernel32.dll"));
	const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(self);
	const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(reinterpret_cast<const uint8_t*>(self) + dos->e_lfanew);
	CHECK_EQ(ImageEntryPoint(self), reinterpret_cast<uintptr_t>(self) + nt->OptionalHeader.AddressOfEntryPoint);
	CHECK_EQ(ImageEntryPoint(nullptr), uintptr_t{0});
}

// One game per player (src/xlive/core/OneGame.hxx): this test process stands in for the game.
void TestOneGame() {
	CHECK(!xlive::SeveralGamesMeant(nullptr));
	CHECK(!xlive::SeveralGamesMeant(L""));
	CHECK(xlive::SeveralGamesMeant(L"0"));   // the e2e harness's first instance
	wchar_t path[MAX_PATH];
	CHECK(GetModuleFileNameW(nullptr, path, MAX_PATH) != 0);
	std::wstring name = wcsrchr(path, L'\\') + 1;
	const DWORD self = GetCurrentProcessId();
	CHECK(xlive::OtherProcessNamed(name.c_str(), self) != self);  // never itself (another worktree's run may be up)
	CHECK(xlive::OtherProcessNamed(name.c_str(), 0) != 0);        // seen from any other process, one of that name is found
	for (wchar_t& c : name) c = static_cast<wchar_t>(towupper(c));
	CHECK(xlive::OtherProcessNamed(name.c_str(), 0) != 0);        // whatever the name's case
	CHECK_EQ(xlive::OtherProcessNamed(L"sfxt-no-such-game.exe", 0), 0u);
	CHECK(xlive::AlreadyRunningText(L"SFTK.exe", 1234).find(L"process 1234") != std::wstring::npos);
	CHECK(xlive::AlreadyRunningText(L"Game.exe", 1234).find(L"end Game.exe") != std::wstring::npos);
	CHECK(xlive::AlreadyRunningText(L"SFTK.exe", 0).find(L"SfxtLauncher.exe") != std::wstring::npos);   // no game yet: another start
	// The claim, on a name of this run's own: the first start has it, every later one does not, and the game's hold
	// (the sidecar's) refuses nobody.
	const std::wstring claim = L"Local\\SfxtEmberOneGameTest-" + std::to_wstring(self);
	CHECK(xlive::ClaimOneGame(claim.c_str()));
	CHECK(!xlive::ClaimOneGame(claim.c_str()));
	xlive::HoldOneGame(claim.c_str());
	CHECK(!xlive::ClaimOneGame(claim.c_str()));
}

} // namespace

int main() {
	TestIni();
	TestResolve();
	TestEnvFile();
	TestPlan();
	TestPatch();
	TestImage();
	TestOneGame();
	std::puts("SfxtXliveDropIn: ok");
	return 0;
}
