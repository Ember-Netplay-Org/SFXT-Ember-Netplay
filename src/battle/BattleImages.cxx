#include "battle/BattleImages.hxx"

#include <algorithm>
#include <cstdio>

namespace sfxt::battle {
namespace {

constexpr std::size_t kNamedAtMost = 6;

} // namespace

void BattleImages::Prepare(int slots) {
	slots_.resize(static_cast<std::size_t>(std::max(slots, 0)));
	for (Image& image : slots_) {
		image.parts.reserve(kMaxParts);
		image.parts.clear();
		image.recorded = false;
	}
	recording_ = nullptr;
}

game::HashPartSink& BattleImages::Record(int slot, std::uint32_t stream) {
	recording_ = &slots_.at(static_cast<std::size_t>(slot));
	recording_->parts.clear();
	recording_->recorded = true;
	Add("sim stream", stream);
	return *this;
}

void BattleImages::Add(const char* what, std::uint64_t hash) {
	std::vector<Part>& parts = recording_->parts;
	if (parts.size() == kMaxParts) return; // past it nothing more is named (never seen: a battle has ~100 parts)
	std::uint32_t ordinal = 0;
	for (const Part& part : parts) ordinal += part.what == what ? 1u : 0u;
	parts.push_back({what, ordinal, hash});
}

void BattleImages::Memento(std::size_t ringClass, std::uint64_t hash) {
	const char* name = hash_->RingClassName(ringClass);
	Add(name ? name : "memento of a class with no mask row", hash);
}

void BattleImages::Region(const game::ExtraRegion& region, std::uint64_t hash) {
	Add(game::Describe(region.part), hash);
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
		if (match == other.end() || match->hash != part.hash) name(part);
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
