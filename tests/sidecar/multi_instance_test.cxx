// The boot patches (BUILD_PLAN D5 and the save user), on the bytes RX2 read at the sites (docs/design/online/
// ADDRESSES.md): Community fc1d9604 has the multi-instance jump built in, retail 1.4 13d7 and Steam need it, anything
// else is left alone. The patch runs on a read-only executable page, as the game's .text is.
#include <windows.h>

#include <cstring>

#include "Instance.hxx"
#include "OnlineBuild.hxx"
#include "test_support.hxx"

using namespace sfxt;
using namespace sfxt::instance;

namespace {

// 0x56C654 (C) / 0x56CB04 (S): cmp eax, 0B7h; then C `jmp short loc_56C6A1`, S `jnz short loc_56CB51` (+0x46 both).
constexpr uint8_t kCommunitySite[kMultiInstanceSiteSize] = {0x3D, 0xB7, 0x00, 0x00, 0x00, 0xEB, 0x46};
constexpr uint8_t kRetailSite[kMultiInstanceSiteSize] = {0x3D, 0xB7, 0x00, 0x00, 0x00, 0x75, 0x46};

// A page like the game's .text: the bytes, then PAGE_EXECUTE_READ, so the patch must open it itself.
class CodePage {
public:
	CodePage(const uint8_t* bytes, size_t size) : size_(size) {
		page_ = static_cast<uint8_t*>(VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
		CHECK(page_ != nullptr);
		memcpy(page_, bytes, size);
		DWORD old;
		CHECK(VirtualProtect(page_, 4096, PAGE_EXECUTE_READ, &old));
	}
	~CodePage() { VirtualFree(page_, 0, MEM_RELEASE); }
	uint8_t* data() { return page_; }
	bool Equals(const uint8_t* bytes) const { return !memcmp(page_, bytes, size_); }
	DWORD Protection() const {
		MEMORY_BASIC_INFORMATION info{};
		VirtualQuery(page_, &info, sizeof info);
		return info.Protect;
	}

private:
	uint8_t* page_;
	size_t size_;
};

void CommunityIsBuiltIn() {
	CodePage site(kCommunitySite, sizeof kCommunitySite);
	CHECK(PatchMultiInstance(site.data()) == MultiInstance::BuiltIn);
	CHECK(site.Equals(kCommunitySite));
}

void RetailIsPatched() {
	CodePage site(kRetailSite, sizeof kRetailSite);
	CHECK(PatchMultiInstance(site.data()) == MultiInstance::Patched);
	CHECK(site.Equals(kCommunitySite)); // only the opcode changed: the same target as the Fix's jump
	CHECK_EQ(site.Protection(), static_cast<DWORD>(PAGE_EXECUTE_READ));
	CHECK(PatchMultiInstance(site.data()) == MultiInstance::BuiltIn); // a second run finds it done
}

void GarbageIsUnknown() {
	const uint8_t garbage[][kMultiInstanceSiteSize] = {
		{0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90},
		{0x3D, 0xB7, 0x00, 0x00, 0x00, 0x74, 0x46}, // je: some other build's logic
		{0x3D, 0xB8, 0x00, 0x00, 0x00, 0x75, 0x46}, // another error code: not the single-instance check
		{0x83, 0xF8, 0xB7, 0x75, 0x46, 0x90, 0x90}, // cmp eax, imm8: the jump is elsewhere
	};
	for (const auto& bytes : garbage) {
		CodePage site(bytes, sizeof bytes);
		CHECK(PatchMultiInstance(site.data()) == MultiInstance::Unknown);
		CHECK(site.Equals(bytes));
	}
}

// 0x82309D (C, ADDRESSES.md spect.fix): fc1d `jmp short +5`, 13d7 `jz short +5`.
void SpectatorRoundFix() {
	const uint8_t stock[] = {0x74, 0x05}, fixed[] = {0xEB, 0x05};
	{
		CodePage site(fixed, sizeof fixed);
		CHECK(PatchSpectatorRound(site.data()) == SpectatorRound::BuiltIn);
		CHECK(site.Equals(fixed));
	}
	{
		CodePage site(stock, sizeof stock);
		CHECK(PatchSpectatorRound(site.data()) == SpectatorRound::Patched);
		CHECK(site.Equals(fixed));
		CHECK_EQ(site.Protection(), static_cast<DWORD>(PAGE_EXECUTE_READ));
		CHECK(PatchSpectatorRound(site.data()) == SpectatorRound::BuiltIn);
	}
	const uint8_t garbage[][2] = {{0x74, 0x06}, {0x75, 0x05}, {0x90, 0x90}};
	for (const auto& bytes : garbage) {
		CodePage site(bytes, sizeof bytes);
		CHECK(PatchSpectatorRound(site.data()) == SpectatorRound::Unknown);
		CHECK(site.Equals(bytes));
	}
}

// 0x7F92F8 (C) / 0x7FE4F8 (S): push 1, the signed-in user's save.
void SaveUserGoesOffline() {
	const uint8_t stock[] = {0x6A, 0x01}, offline[] = {0x6A, 0x02};
	{
		CodePage push(stock, sizeof stock);
		CHECK(PatchSaveXuid(push.data(), false) == SaveXuid::Offline);
		CHECK(push.Equals(offline));
		CHECK_EQ(push.Protection(), static_cast<DWORD>(PAGE_EXECUTE_READ));
	}
	{
		CodePage push(stock, sizeof stock);
		CHECK(PatchSaveXuid(push.data(), true) == SaveXuid::Online); // SFXT_SAVE_XUID=online: a save per XUID
		CHECK(push.Equals(stock));
	}
	{
		CodePage push(offline, sizeof offline);
		CHECK(PatchSaveXuid(push.data(), false) == SaveXuid::Offline);
		CHECK(push.Equals(offline));
	}
	const uint8_t other[][2] = {{0x6A, 0x03}, {0x68, 0x01}, {0x90, 0x90}};
	for (const auto& bytes : other) {
		CodePage push(bytes, sizeof bytes);
		CHECK(PatchSaveXuid(push.data(), false) == SaveXuid::Unknown);
		CHECK(push.Equals(bytes));
	}
}

// The table rows the patches read: the jump right after the 5-byte cmp, the push's imm8 one byte after its opcode
// (RX2: saveXuidPush is the imm8), and the names System.cxx's Build table uses.
void TableRows() {
	const OnlineBuild* community = FindOnlineBuild("Community Fix v1.1");
	const OnlineBuild* steam = FindOnlineBuild("Steam");
	CHECK(community && steam);
	CHECK_EQ(community->multiInstanceCmp, static_cast<uintptr_t>(0x56C654));
	CHECK_EQ(community->multiInstanceJump, community->multiInstanceCmp + kMultiInstanceCmpSize);
	CHECK_EQ(steam->multiInstanceJump, steam->multiInstanceCmp + kMultiInstanceCmpSize);
	CHECK_EQ(community->saveXuidPush, static_cast<uintptr_t>(0x7F92F9));
	CHECK_EQ(steam->saveXuidPush, static_cast<uintptr_t>(0x7FE4F9));
	CHECK_EQ(community->inputRoundReset, static_cast<uintptr_t>(0x823040));
	CHECK_EQ(community->computerRank, static_cast<uintptr_t>(0x11C1614));
	// Fast boot (FAST_BOOT.md §6): the five fast boot fields, so a missed initializer shows as 0 here.
	CHECK_EQ(community->titlePressWait, static_cast<uintptr_t>(0x9F7870));
	CHECK_EQ(community->fastBootCountdown, static_cast<uintptr_t>(0x9F80DF));
	CHECK_EQ(community->dialogOpen, static_cast<uintptr_t>(0x9E03A0));
	CHECK_EQ(community->padDevices, static_cast<uintptr_t>(0x7C9A40));
	CHECK_EQ(community->padAssign, static_cast<uintptr_t>(0x7A5420));
	CHECK_EQ(steam->titlePressWait, static_cast<uintptr_t>(0x9FBFD0));
	CHECK_EQ(steam->fastBootCountdown, static_cast<uintptr_t>(0x9FC83F));
	CHECK_EQ(steam->dialogOpen, static_cast<uintptr_t>(0x9E4C60));
	CHECK_EQ(steam->padDevices, static_cast<uintptr_t>(0x7CE650));
	CHECK_EQ(steam->padAssign, static_cast<uintptr_t>(0x7A5C90));
	// Room to lobby (FLOW): Community only; Steam's zeros keep the feature off there.
	CHECK_EQ(community->menuEventPoll, static_cast<uintptr_t>(0xA84170));
	CHECK_EQ(community->menuListenerVftable, static_cast<uintptr_t>(0xE11574));
	CHECK_EQ(community->saveDataManager, static_cast<uintptr_t>(0x4089B0));
	CHECK_EQ(community->sessionSystem, static_cast<uintptr_t>(0xAF6960));
	CHECK_EQ(steam->menuEventPoll, uintptr_t{0});
	CHECK_EQ(steam->sessionSystem, uintptr_t{0});
	// The replay recorder (REPLAY): both builds, so a missed initializer shows as 0 here.
	CHECK_EQ(community->replayIoGlobal, static_cast<uintptr_t>(0x11C7430));
	CHECK_EQ(community->replayIoVftable, static_cast<uintptr_t>(0xE3B44C));
	CHECK_EQ(community->replayCodecVftable, static_cast<uintptr_t>(0xE4599C));
	CHECK_EQ(community->replayDirectorVftable, static_cast<uintptr_t>(0xE3A2FC));
	CHECK_EQ(steam->replayIoGlobal, static_cast<uintptr_t>(0x11CD638));
	CHECK_EQ(steam->replayIoVftable, static_cast<uintptr_t>(0xE4047C));
	CHECK_EQ(steam->replayCodecVftable, static_cast<uintptr_t>(0xE4AB44));
	CHECK_EQ(steam->replayDirectorVftable, static_cast<uintptr_t>(0xE3F32C));
	// The notices (UNLOCK, NOTICES.md): both builds, so a missed initializer shows as 0 here.
	CHECK_EQ(community->dialogManager, static_cast<uintptr_t>(0x40C6B0));
	CHECK_EQ(community->mainMenuReady, static_cast<uintptr_t>(0x9F2A30));
	CHECK_EQ(steam->dialogManager, static_cast<uintptr_t>(0x4168A0));
	CHECK_EQ(steam->mainMenuReady, static_cast<uintptr_t>(0x9F7190));
	// The direct lobby entry (HOOKS): Community only, the first and the last column, so a missed initializer shows.
	CHECK_EQ(community->flowManager, static_cast<uintptr_t>(0x11C5FDC));
	CHECK_EQ(community->rootLaunch, static_cast<uintptr_t>(0xBA7C50));
	CHECK_EQ(community->gameXliveCreate, static_cast<uintptr_t>(0x7BC340));
	CHECK_EQ(community->charaCodes, static_cast<uintptr_t>(0xF84CD0));
	CHECK_EQ(steam->flowManager, uintptr_t{0});
	CHECK_EQ(steam->charaCodes, uintptr_t{0});
	CHECK(FindOnlineBuild("Retail 1.0") == nullptr);
	CHECK(FindOnlineBuild(nullptr) == nullptr);
}

} // namespace

int main() {
	CommunityIsBuiltIn();
	RetailIsPatched();
	GarbageIsUnknown();
	SpectatorRoundFix();
	SaveUserGoesOffline();
	TableRows();
	std::puts("Multi-instance patch passed");
	return 0;
}
