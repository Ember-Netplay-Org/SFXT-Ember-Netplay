#include "BattleAddresses.hxx"

#include <windows.h>

#include <array>

#include "CodePatch.hxx"

namespace sfxt::game {
namespace {

// "55 8B ?? 83" as -1 for ??, one entry per three characters.
template <std::size_t N> constexpr std::array<short, N / 3> Sig(const char (&text)[N]) {
	auto hex = [](char c) { return c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10; };
	std::array<short, N / 3> bytes{};
	for (std::size_t i = 0; i < bytes.size(); ++i) {
		bytes[i] = text[3 * i] == '?' ? short(-1) : short(hex(text[3 * i]) * 16 + hex(text[3 * i + 1]));
	}
	return bytes;
}

// One signature array per function row; the other row kinds carry no storage.
#define CODE(group, field, steam, community, sig) constexpr auto kSig_##group##_##field = Sig(sig);
#define VTABLE(group, field, steam, community, name)
#define DATA(group, field, steam, community)
#define OFFSET(group, field, steam, community)
#define RING(group, field, key)
#define SEED(group, field, steamCtor, communityCtor, at)
#include "BattleAddresses.inc"
#undef CODE
#undef VTABLE
#undef DATA
#undef OFFSET
#undef RING
#undef SEED

constexpr MementoEntry kSteamMementos[] = {
#include "MementoTable.inc"
};
constexpr MementoEntry kCommunityMementos[] = {
#include "MementoTable.Community.inc"
};

constexpr std::uintptr_t Pick(bool steam, std::uintptr_t s, std::uintptr_t c) {
	return steam ? s : c;
}

constexpr BattleAddresses Make(ExeBuild build) {
	const bool steam = build == ExeBuild::Steam;
	BattleAddresses a;
#define CODE(group, field, s, c, sig) a.group.field = Code{Pick(steam, s, c), kSig_##group##_##field};
#define VTABLE(group, field, s, c, name) a.group.field = Vtable{Pick(steam, s, c)};
#define DATA(group, field, s, c) a.group.field = Global{Pick(steam, s, c)};
#define OFFSET(group, field, s, c) a.group.field = Pick(steam, s, c);
#define RING(group, field, key) a.rings.Add(a.group.field, key);
#define SEED(group, field, steamCtor, communityCtor, at) a.seeds.Add(a.group.field, at);
#include "BattleAddresses.inc"
#undef CODE
#undef VTABLE
#undef DATA
#undef OFFSET
#undef RING
#undef SEED
	a.objects.mementos = steam ? kSteamMementos : kCommunityMementos;
	a.objects.mementoCount = steam ? std::size(kSteamMementos) : std::size(kCommunityMementos);
	return a;
}

constexpr BattleAddresses kSteam = Make(ExeBuild::Steam);
constexpr BattleAddresses kCommunity = Make(ExeBuild::Community);

constexpr DWORD kSteamLinkTime = 0x515E967B;
constexpr DWORD kCommunityLinkTime = 0x515E88D7;

} // namespace

const char* Name(ExeBuild build) {
	return build == ExeBuild::Steam ? "Steam" : "Community";
}

const char* Describe(DetectError error) {
	switch (error) {
	case DetectError::NotAnImage: return "not a PE image";
	case DetectError::UnknownBuild: return "a build of SFTK.exe this version does not know";
	case DetectError::Packed: return "SFTK.exe is still packed (its code is encrypted until it runs)";
	}
	return "";
}

const BattleAddresses* BattleAddressesFor(ExeBuild build) {
	return build == ExeBuild::Steam ? &kSteam : &kCommunity;
}

const void* MainImage() {
	return GetModuleHandleW(nullptr);
}

DetectResult Detect(const void* image) {
	const auto* base = static_cast<const std::uint8_t*>(image);
	const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
	if (dos->e_magic != IMAGE_DOS_SIGNATURE) return DetectError::NotAnImage;
	const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
	if (nt->Signature != IMAGE_NT_SIGNATURE) return DetectError::NotAnImage;
	ExeBuild build;
	if (nt->FileHeader.TimeDateStamp == kSteamLinkTime) build = ExeBuild::Steam;
	else if (nt->FileHeader.TimeDateStamp == kCommunityLinkTime) build = ExeBuild::Community;
	else return DetectError::UnknownBuild;
	const Code& update = BattleAddressesFor(build)->system.update;
	const std::uintptr_t rva = update.va - kPreferredBase;
	if (rva + update.prologue.size() > nt->OptionalHeader.SizeOfImage) return DetectError::Packed;
	return PatternMatchesAt(update.prologue, base + rva) ? DetectResult(build) : DetectResult(DetectError::Packed);
}

} // namespace sfxt::game
