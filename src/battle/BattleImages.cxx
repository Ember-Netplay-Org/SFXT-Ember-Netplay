#include "battle/BattleImages.hxx"

#include <algorithm>
#include <cstdio>

namespace sfxt::battle {
namespace {

constexpr std::uint64_t kFnvBasis = 0xcbf29ce484222325ull, kFnvPrime = 0x100000001b3ull;
constexpr std::size_t kNamedAtMost = 6;

std::uint64_t Fnv(std::uint64_t hash, std::span<const std::uint8_t> bytes) {
	for (const std::uint8_t byte : bytes) hash = (hash ^ byte) * kFnvPrime;
	return hash;
}

} // namespace

BattleImages::BattleImages(const game::BattleAddresses& a) : addresses_(&a), masks_(game::ClassMasks(a)) {}

void BattleImages::Prepare(int slots) {
	slots_.resize(static_cast<std::size_t>(std::max(slots, 0)));
	for (Image& image : slots_) {
		image.parts.reserve(kMaxParts);
		image.parts.clear();
		image.recorded = false;
	}
}

void BattleImages::Add(Image& image, const char* what, std::uint64_t digest) {
	if (image.parts.size() == kMaxParts) return; // past it nothing more is named (never seen: a battle has ~100 parts)
	std::uint32_t ordinal = 0;
	for (const Part& part : image.parts) ordinal += part.what == what;
	image.parts.push_back({what, ordinal, digest});
}

const char* BattleImages::ClassName(std::size_t ringClass) const {
	const game::Vtable vtable = game::RingClassVtable(*addresses_, ringClass);
	for (const game::ClassMask& mask : masks_) {
		if (vtable.Present() && mask.vtable.va == vtable.va) return mask.name;
	}
	return "memento of a class with no mask row";
}

std::uint64_t BattleImages::Digest(std::span<const game::MaskGroup> groups, std::span<const std::uint8_t> bytes,
                                   std::uint32_t from) const {
	std::array<game::ByteRange, game::kMaxHashedParts> parts;
	const std::size_t count = game::HashedParts(groups, game::HashScope::Local, false,
	                                            {from, static_cast<std::uint32_t>(bytes.size())}, parts);
	std::uint64_t hash = kFnvBasis;
	for (std::size_t i = 0; i < count; ++i) {
		const std::uint32_t end = std::min<std::uint32_t>(parts[i].end, static_cast<std::uint32_t>(bytes.size()));
		if (parts[i].begin < end) hash = Fnv(hash, bytes.subspan(parts[i].begin, end - parts[i].begin));
	}
	return hash;
}

void BattleImages::Record(int slot, const game::BattleSystem& s, game::FrameKey key, const game::ExtrasImage& extras,
                          std::uint32_t stream) {
	Image& image = slots_.at(static_cast<std::size_t>(slot));
	image.parts.clear();
	image.recorded = true;
	game::ForEachRecorded(s, key, [&](const game::RecordedEntry& entry) {
		if (entry.status != game::Recorded::Entry) {
			Add(image, entry.status == game::Recorded::Stale ? "memento not recorded under the key" : "memento in an unknown ring", 0);
			return;
		}
		const char* name = ClassName(entry.ring.ringClass);
		std::span<const game::MaskGroup> groups;
		for (const game::ClassMask& mask : masks_) {
			if (mask.name == name) groups = mask.groups;
		}
		Add(image, name, Digest(groups, entry.memento, game::kMementoVtable.end));
	});
	// The gap list's regions by what they hold (BattleExtras.hxx E1-E9).
	const game::BattleAddresses& a = *addresses_;
	for (const game::ExtraRegion& region : extras.regions) {
		const std::span<const std::uint8_t> bytes = extras.bytes.subspan(region.offset, region.size);
		std::span<const game::MaskGroup> groups;
		for (const game::RegionMask& mask : game::RegionMasks()) {
			if (mask.kind == region.kind) groups = mask.groups;
		}
		const char* name = "extra (plain)";
		switch (region.kind) {
		case game::RegionKind::FighterTail: name = "extra E2 fighter tail"; break;
		case game::RegionKind::Motion: name = "extra E3 motion"; break;
		case game::RegionKind::EmbeddedSeed: name = "extra E9 embedded seed"; break;
		case game::RegionKind::Plain:
			if (!region.owner) name = "extra E6 pause masks";
			else if (region.ownerVtable == s.Resolved(a.input.director)) name = "extra E1 input window";
			else if (region.ownerVtable == s.Resolved(a.objects.matchDirector)) name = "extra E7 freeze latch";
			else if (region.ownerVtable == s.Resolved(a.objects.timeDirector)) name = "extra E5 time state";
			else if (region.ownerVtable == s.Resolved(a.objects.charaActor)) name = "extra E4/E8 fighter timers or voice";
			else if (region.ownerVtable == s.Resolved(a.objects.projectileActor)) name = "extra E4 projectile timers";
			break;
		}
		Add(image, name, Digest(groups, bytes, 0));
	}
	Add(image, "sim stream", stream);
}

void BattleImages::Keep(int slot, int tag) {
	kept_[tag] = slots_.at(static_cast<std::size_t>(slot));
}

std::string BattleImages::Describe(int tagA, int tagB) const {
	const auto a = kept_.find(tagA), b = kept_.find(tagB);
	if (a == kept_.end() || b == kept_.end() || !a->second.recorded || !b->second.recorded) return {};
	std::string out;
	std::size_t differing = 0;
	const auto name = [&](const Part& part) {
		if (differing++ >= kNamedAtMost) return;
		char line[160];
		std::snprintf(line, sizeof line, "%s%s #%u", out.empty() ? "" : ", ", part.what, part.ordinal);
		out += line;
	};
	const std::vector<Part>& first = a->second.parts;
	const std::vector<Part>& other = b->second.parts;
	for (const Part& part : first) {
		const auto match = std::find_if(other.begin(), other.end(),
		                                [&](const Part& o) { return o.what == part.what && o.ordinal == part.ordinal; });
		if (match == other.end() || match->digest != part.digest) name(part);
	}
	for (const Part& part : other) {
		const auto match = std::find_if(first.begin(), first.end(),
		                                [&](const Part& o) { return o.what == part.what && o.ordinal == part.ordinal; });
		if (match == first.end()) name(part);
	}
	if (differing > kNamedAtMost) out += " and " + std::to_string(differing - kNamedAtMost) + " more";
	return out;
}

} // namespace sfxt::battle
