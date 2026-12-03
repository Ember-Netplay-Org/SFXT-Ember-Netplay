#include "battle/BattleImages.hxx"

#include <algorithm>
#include <cstdio>

namespace sfxt::battle {
namespace {

constexpr std::size_t kNamedAtMost = 6;
constexpr std::size_t kRunsPerPart = 4;   // differing byte runs named per part
constexpr std::size_t kRunGap = 4;        // runs closer than this are one run
constexpr std::size_t kShownBytes = 8;    // bytes of each side shown per run

void AppendHex(std::string& out, std::span<const std::uint8_t> bytes) {
	static constexpr char kDigits[] = "0123456789abcdef";
	for (const std::uint8_t b : bytes) {
		out += kDigits[b >> 4];
		out += kDigits[b & 15];
	}
}

// Offset in the part of the n-th kept byte.
std::uint32_t OffsetOf(std::span<const game::ByteRange> ranges, std::size_t n) {
	for (const game::ByteRange& r : ranges) {
		const std::size_t size = r.end - r.begin;
		if (n < size) return r.begin + static_cast<std::uint32_t>(n);
		n -= size;
	}
	return 0xFFFFFFFFu;
}

// " +0xB..+0xE: <first>/<other>" for the first differing runs of two parts' kept bytes.
std::string ByteRuns(const ImagePart& a, const ImagePart& b) {
	if (a.bytes.size() != b.bytes.size() || !std::equal(a.ranges.begin(), a.ranges.end(), b.ranges.begin(), b.ranges.end(),
	                                                      [](const auto& x, const auto& y) { return x.begin == y.begin && x.end == y.end; }))
		return " (the hashed ranges differ: sizes " + std::to_string(a.bytes.size()) + " and " + std::to_string(b.bytes.size()) + ")";
	std::string out;
	std::size_t runs = 0, i = 0;
	const std::size_t n = a.bytes.size();
	while (i < n && runs < kRunsPerPart) {
		if (a.bytes[i] == b.bytes[i]) {
			++i;
			continue;
		}
		std::size_t end = i + 1, same = 0;
		for (std::size_t j = end; j < n && same < kRunGap; ++j) {
			if (a.bytes[j] != b.bytes[j]) {
				end = j + 1;
				same = 0;
			} else {
				++same;
			}
		}
		char head[48];
		std::snprintf(head, sizeof head, " +0x%X..+0x%X:", OffsetOf(a.ranges, i), OffsetOf(a.ranges, end - 1) + 1);
		out += head;
		const std::size_t shown = std::min(end - i, kShownBytes);
		AppendHex(out, a.bytes.subspan(i, shown));
		out += '/';
		AppendHex(out, b.bytes.subspan(i, shown));
		++runs;
		i = end;
	}
	return out;
}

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

std::string BattleImages::DescribeBytes(int tagA, int tagB) const {
	const Image* a = Kept(tagA);
	const Image* b = Kept(tagB);
	if (!a || !b) return {};
	std::string out;
	std::size_t named = 0;
	Pair(*a, *b, [&](const Part* first, const Part* other) {
		if (!first || !other || first->hash == other->hash || named >= kNamedAtMost) return;
		++named;
		char head[160];
		std::snprintf(head, sizeof head, "%s%s #%u:", out.empty() ? "" : "; ", first->what, first->ordinal);
		out += head;
		const ImagePart x = View(*a, *first), y = View(*b, *other);
		out += x.bytes.empty() || y.bytes.empty() ? std::string(" (no bytes kept)") : ByteRuns(x, y);
	});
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
