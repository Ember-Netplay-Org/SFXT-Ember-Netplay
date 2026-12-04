// Where the PS3/Vita guest characters' patches go (GuestSites.hxx): the Community build's sites, the only build they are
// ported to, built from GuestSites.inc's rows.
#include "GuestSites.hxx"

#include <array>
#include <string_view>

namespace sfxt::guests {
namespace {

// A SITE row's bytes ("C6 45 FC" as three), at most kMaxSiteBytes.
struct SiteBytes {
	std::array<std::uint8_t, kMaxSiteBytes> data{};
	std::uint8_t size = 0;
};
constexpr SiteBytes Parse(std::string_view text) {
	auto hex = [](char c) { return c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10; };
	SiteBytes bytes;
	for (std::size_t i = 0; i + 1 < text.size(); i += 3)
		bytes.data[bytes.size++] = static_cast<std::uint8_t>(hex(text[i]) * 16 + hex(text[i + 1]));
	return bytes;
}

// A SITE row's guest: the code's Guest, or kAnyGuest for ANY.
constexpr std::uint8_t GuestOf(std::string_view code) {
	for (std::uint8_t g = 0; g < kGuestCount; ++g)
		if (code == kCodes[g]) return g;
	return kAnyGuest;
}

constexpr Site MakeSite(std::uintptr_t va, std::string_view guest, std::string_view original, std::string_view patched) {
	const SiteBytes from = Parse(original), to = Parse(patched);
	Site site{va, GuestOf(guest), from.size, {}, {}};
	for (std::size_t i = 0; i < from.size; ++i) site.orig[i] = from.data[i];
	for (std::size_t i = 0; i < to.size; ++i) site.patched[i] = to.data[i];
	return site;
}

// The demo overlay's two imm32s by their file: the .emz (vf1) and the .gfx (vf5).
constexpr std::size_t DemoOverlayIndex(std::string_view file) {
	return file == "emz" ? 0 : 1;
}

// Every SITE row, in the file's order, with its list and name.
enum class List { select, load, cache, story, one };
struct SiteRow {
	List list;
	std::string_view name;
	Site site;
};
constexpr SiteRow kSiteRows[] = {
#define SITE(list, name, steam, community, guest, original, patched) {List::list, #name, MakeSite(community, guest, original, patched)},
#define CODE(group, field, steam, community, sig)
#define VTABLE(group, field, steam, community, name)
#define DATA(group, field, steam, community)
#define TEXT(group, field, steam, community, text)
#include "GuestSites.inc"
#undef SITE
#undef CODE
#undef VTABLE
#undef DATA
#undef TEXT
};

// One feature's list: its rows' sites, in the file's order.
template <List L> constexpr std::size_t CountOf() {
	std::size_t count = 0;
	for (const SiteRow& row : kSiteRows) count += row.list == L;
	return count;
}
template <List L> constexpr std::array<Site, CountOf<L>()> SitesOf() {
	std::array<Site, CountOf<L>()> sites{};
	std::size_t i = 0;
	for (const SiteRow& row : kSiteRows)
		if (row.list == L) sites[i++] = row.site;
	return sites;
}
constexpr auto kSelect = SitesOf<List::select>();
constexpr auto kLoad = SitesOf<List::load>();
constexpr auto kCache = SitesOf<List::cache>();
constexpr auto kStory = SitesOf<List::story>();

// The site a `one` row names.
constexpr Site One(std::string_view name) {
	for (const SiteRow& row : kSiteRows)
		if (row.list == List::one && row.name == name) return row.site;
	return {};
}

constexpr Sites Make() {
	Sites a{};
	a.select = kSelect.data();
	a.selectCount = kSelect.size();
	a.load = kLoad.data();
	a.loadCount = kLoad.size();
	a.cache = kCache.data();
	a.cacheCount = kCache.size();
	a.story = kStory.data();
	a.storyCount = kStory.size();
	a.propRemap = One("propRemap");
	a.propCtorCall = One("propCtorCall");
	a.menuGun = One("menuGun");
	a.bonesBlendCall = One("bonesBlendCall");
	a.bonesMissing = One("bonesMissing");
	a.textureAliases = One("textureAliases");
	a.storyTeamsCall = One("storyTeamsCall");
	// The code table's entries that hold "UKN" (F1): the online index of each guest.
	const std::uint8_t codeIndex[kGuestCount] = {19, 45, 52, 53, 54};
	for (std::uint8_t g = 0; g < kGuestCount; ++g) a.codeIndex[g] = codeIndex[g];
	// The addresses: a field of Sites (group guests) or an entry of one of its arrays (the group names the array).
#define SITE(list, name, steam, community, guest, original, patched)
#define CODE(group, field, steam, community, sig) ROW_##group(field, community)
#define VTABLE(group, field, steam, community, name) ROW_##group(field, community)
#define DATA(group, field, steam, community) ROW_##group(field, community)
#define TEXT(group, field, steam, community, text) ROW_##group(field, community)
#define ROW_guests(field, va) a.field = va;
#define ROW_codeStrings(field, va) a.codeStrings[k##field] = va;
#define ROW_vsMusic(field, va) a.vsMusic[k##field] = va;
#define ROW_demoOverlay(field, va) a.demoOverlay[DemoOverlayIndex(#field)] = va;
#include "GuestSites.inc"
#undef SITE
#undef CODE
#undef VTABLE
#undef DATA
#undef TEXT
#undef ROW_guests
#undef ROW_codeStrings
#undef ROW_vsMusic
#undef ROW_demoOverlay
	return a;
}

constexpr Sites kCommunity = Make();

} // namespace

const Sites* SitesFor(game::ExeBuild build) {
	return build == game::ExeBuild::Community ? &kCommunity : nullptr;
}

} // namespace sfxt::guests
