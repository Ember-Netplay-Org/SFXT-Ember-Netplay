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
		image.ranges.clear();
		image.bytes.clear();
		if (keepBytes_) {
			image.ranges.reserve(kMaxRanges);
			image.bytes.reserve(kMaxBytes);
		}
		image.recorded = image.bytesCut = false;
	}
	recording_ = nullptr;
}

game::HashPartSink& BattleImages::Record(int slot, std::uint32_t stream) {
	recording_ = &slots_.at(static_cast<std::size_t>(slot));
	recording_->parts.clear();
	recording_->ranges.clear();
	recording_->bytes.clear();
	recording_->recorded = true;
	recording_->bytesCut = false;
	const std::uint8_t* streamBytes = reinterpret_cast<const std::uint8_t*>(&stream);
	const game::ByteRange whole{0, sizeof stream};
	Add("sim stream", stream, {streamBytes, sizeof stream}, {&whole, 1});
	return *this;
}

void BattleImages::Add(const char* what, std::uint64_t hash, std::span<const std::uint8_t> bytes,
                       std::span<const game::ByteRange> hashed) {
	Image& image = *recording_;
	if (image.parts.size() == kMaxParts) return; // past it nothing more is named (never seen: a battle has ~100 parts)
	std::uint32_t ordinal = 0;
	for (const Part& part : image.parts) ordinal += part.what == what ? 1u : 0u;
	Part part{what, ordinal, hash, static_cast<std::uint32_t>(image.ranges.size()), 0, static_cast<std::uint32_t>(image.bytes.size())};
	if (keepBytes_ && !image.bytesCut && !bytes.empty()) {
		std::size_t size = 0;
		for (const game::ByteRange& r : hashed) size += r.end - r.begin;
		if (image.ranges.size() + hashed.size() > kMaxRanges || image.bytes.size() + size > kMaxBytes) {
			image.bytesCut = true;
		} else {
			for (const game::ByteRange& r : hashed) {
				image.ranges.push_back(r);
				image.bytes.insert(image.bytes.end(), bytes.begin() + r.begin, bytes.begin() + r.end);
			}
			part.rangeCount = static_cast<std::uint32_t>(hashed.size());
		}
	}
	image.parts.push_back(part);
}

void BattleImages::Memento(std::size_t ringClass, std::uint64_t hash, std::span<const std::uint8_t> bytes,
                           std::span<const game::ByteRange> hashed) {
	const char* name = hash_->RingClassName(ringClass);
	Add(name ? name : "memento of a class with no mask row", hash, bytes, hashed);
}

void BattleImages::Region(const game::ExtraRegion& region, std::uint64_t hash, std::span<const std::uint8_t> bytes,
                          std::span<const game::ByteRange> hashed) {
	Add(game::Describe(region.part), hash, bytes, hashed);
}

void BattleImages::Contents(std::size_t ringClass, std::uint64_t hash, std::span<const game::VectorDigest> vectors,
                           std::span<const std::span<const std::uint8_t>> elements) {
	const char* name = hash_->RingClassVectorsName(ringClass);
	const auto* digests = reinterpret_cast<const std::uint8_t*>(vectors.data());
	contents_.assign(digests, digests + vectors.size_bytes());
	if (keepBytes_) {
		for (const std::span<const std::uint8_t> e : elements) contents_.insert(contents_.end(), e.begin(), e.end());
	}
	const game::ByteRange whole{0, static_cast<std::uint32_t>(contents_.size())};
	Add(name ? name : "vectors of a class with no mask row", hash, contents_, {&whole, 1});
}

void BattleImages::Keep(int slot, int tag) {
	kept_[tag] = slots_.at(static_cast<std::size_t>(slot));
}

const BattleImages::Image* BattleImages::Kept(int tag) const {
	const auto at = kept_.find(tag);
	return at == kept_.end() || !at->second.recorded ? nullptr : &at->second;
}

ImagePart BattleImages::View(const Image& image, const Part& part) const {
	const std::span<const game::ByteRange> ranges = std::span(image.ranges).subspan(part.firstRange, part.rangeCount);
	std::size_t size = 0;
	for (const game::ByteRange& r : ranges) size += r.end - r.begin;
	return ImagePart{part.what, part.ordinal, part.hash, ranges, std::span(image.bytes).subspan(part.firstByte, size)};
}

template <class F> void BattleImages::Pair(const Image& a, const Image& b, F&& f) {
	const auto find = [](const Image& in, const Part& part) -> const Part* {
		const auto at = std::find_if(in.parts.begin(), in.parts.end(),
		                             [&](const Part& o) { return o.what == part.what && o.ordinal == part.ordinal; });
		return at == in.parts.end() ? nullptr : &*at;
	};
	for (const Part& part : a.parts) f(&part, find(b, part));
	for (const Part& part : b.parts) {
		if (!find(a, part)) f(static_cast<const Part*>(nullptr), &part);
	}
}

std::string BattleImages::Describe(int tagA, int tagB) const {
	const Image* a = Kept(tagA);
	const Image* b = Kept(tagB);
	if (!a || !b) return {};
	std::string out;
	std::size_t differing = 0;
	Pair(*a, *b, [&](const Part* first, const Part* other) {
		if (first && other && first->hash == other->hash) return;
		if (differing++ >= kNamedAtMost) return;
		const Part& part = first ? *first : *other;
		char line[160];
		std::snprintf(line, sizeof line, "%s%s #%u", out.empty() ? "" : ", ", part.what, part.ordinal);
		out += line;
	});
	if (differing > kNamedAtMost) out += " and " + std::to_string(differing - kNamedAtMost) + " more";
	return out;
}

std::vector<ImagePart> BattleImages::Parts(int tag) const {
	std::vector<ImagePart> parts;
	if (const Image* image = Kept(tag)) {
		parts.reserve(image->parts.size());
		for (const Part& part : image->parts) parts.push_back(View(*image, part));
	}
	return parts;
}

} // namespace sfxt::battle
