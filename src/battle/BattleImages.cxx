#include "battle/BattleImages.hxx"

#include <algorithm>
#include <cstdio>

namespace sfxt::battle {
namespace {

constexpr std::size_t kNamedAtMost = 6;

} // namespace

void SaveImage::Reserve(bool keepBytes) {
	parts_.reserve(kMaxParts);
	reservedBytes_ = keepBytes;
	if (keepBytes) {
		ranges_.reserve(kMaxRanges);
		bytes_.reserve(byteRoom_);
	}
}

void SaveImage::Release() {
	// Moved-from empties, not `= {}` (the initializer-list assignment, which keeps the capacity).
	parts_ = std::vector<Entry>();
	ranges_ = std::vector<game::ByteRange>();
	bytes_ = std::vector<std::uint8_t>();
	contents_ = std::vector<std::uint8_t>();
	contentsRead_ = std::vector<game::ByteRange>();
	reservedBytes_ = keepBytes_ = recorded_ = bytesCut_ = false;
}

void SaveImage::Begin(bool keepBytes) {
	parts_.clear();
	ranges_.clear();
	bytes_.clear();
	keepBytes_ = keepBytes && reservedBytes_;
	recorded_ = true;
	bytesCut_ = false;
}

void SaveImage::AddStream(std::uint32_t stream) {
	const std::uint8_t* streamBytes = reinterpret_cast<const std::uint8_t*>(&stream);
	const game::ByteRange whole{0, sizeof stream};
	Add("sim stream", hash_->SimStreamPart(), stream, false, std::nullopt, {streamBytes, sizeof stream}, {&whole, 1});
}

void SaveImage::Add(const char* what, std::size_t partIndex, std::uint64_t hash, bool stale, std::optional<RegionOwner> owner,
                    std::span<const std::uint8_t> bytes, std::span<const game::ByteRange> hashed) {
	if (parts_.size() == kMaxParts) return; // past it nothing more is named (never seen: a battle has ~100 parts)
	std::uint32_t ordinal = 0;
	for (const Entry& part : parts_) ordinal += part.what == what ? 1u : 0u;
	Entry part{what, ordinal, hash, stale, owner, partIndex, false, static_cast<std::uint32_t>(ranges_.size()), 0,
	           static_cast<std::uint32_t>(bytes_.size())};
	std::size_t size = 0;
	for (const game::ByteRange& r : hashed) size += r.end - r.begin;
	if (keepBytes_ && !bytesCut_ && size > 0) {
		if (ranges_.size() + hashed.size() > kMaxRanges || bytes_.size() + size > byteRoom_) {
			bytesCut_ = true;
		} else {
			for (const game::ByteRange& r : hashed) {
				ranges_.push_back(r);
				bytes_.insert(bytes_.end(), bytes.begin() + r.begin, bytes.begin() + r.end);
			}
			part.rangeCount = static_cast<std::uint32_t>(hashed.size());
		}
	}
	part.cut = keepBytes_ && bytesCut_ && size > 0;
	parts_.push_back(part);
}

// A stale entry (its ring's last record had another key) comes with no bytes and hash 0.
void SaveImage::Memento(std::size_t ringClass, std::uint64_t hash, std::span<const std::uint8_t> bytes,
                        std::span<const game::ByteRange> hashed) {
	const char* name = hash_->RingClassName(ringClass);
	Add(name ? name : "memento of a class with no mask row", ringClass, hash, bytes.empty(), std::nullopt, bytes, hashed);
}

void SaveImage::Region(const game::ExtraRegion& region, std::uint64_t hash, std::span<const std::uint8_t> bytes,
                       std::span<const game::ByteRange> hashed) {
	RegionOwner owner;
	if (region.owner) {
		owner.vtable = region.ownerVtable - reinterpret_cast<std::uintptr_t>(image_) + game::kPreferredBase;
		owner.offset = static_cast<std::uint32_t>(region.at - static_cast<const std::uint8_t*>(region.owner));
	}
	Add(game::Describe(region.part), hash_->RegionPart(region.part), hash, false, owner, bytes, hashed);
}

void SaveImage::Contents(std::size_t ringClass, std::uint64_t hash, std::span<const game::VectorDigest> vectors,
                         std::span<const std::span<const std::uint8_t>> elements, std::span<const game::ElementParts> read) {
	const char* name = hash_->RingClassVectorsName(ringClass);
	const auto* digests = reinterpret_cast<const std::uint8_t*>(vectors.data());
	contents_.assign(digests, digests + vectors.size_bytes());
	contentsRead_.assign(1, {0, static_cast<std::uint32_t>(contents_.size())});
	for (std::size_t i = 0; keepBytes_ && i < elements.size(); ++i) {
		const auto base = static_cast<std::uint32_t>(contents_.size());
		const auto size = static_cast<std::uint32_t>(elements[i].size());
		contents_.insert(contents_.end(), elements[i].begin(), elements[i].end());
		if (read[i].size == 0) {
			contentsRead_.push_back({base, base + size});
			continue;
		}
		for (std::uint32_t at = base; at + read[i].size <= base + size; at += read[i].size) {
			for (const game::ByteRange& part : read[i].Parts()) contentsRead_.push_back({at + part.begin, at + part.end});
		}
	}
	Add(name ? name : "vectors of a class with no mask row", ringClass, hash, false, std::nullopt, contents_, contentsRead_);
}

ImagePart SaveImage::Part(std::size_t i) const {
	const Entry& part = parts_.at(i);
	const std::span<const game::ByteRange> ranges = std::span(ranges_).subspan(part.firstRange, part.rangeCount);
	std::size_t size = 0;
	for (const game::ByteRange& r : ranges) size += r.end - r.begin;
	return ImagePart{part.what, part.ordinal, part.hash, ranges, std::span(bytes_).subspan(part.firstByte, size), part.stale,
	                 part.owner, part.part, part.cut};
}

std::vector<ImagePart> SaveImage::Parts() const {
	std::vector<ImagePart> parts;
	parts.reserve(parts_.size());
	for (std::size_t i = 0; i < parts_.size(); ++i) parts.push_back(Part(i));
	return parts;
}

void BattleImages::Prepare(int slots) {
	slots_.assign(static_cast<std::size_t>(std::max(slots, 0)), SaveImage(*hash_, image_));
	for (SaveImage& image : slots_) image.Reserve(keepBytes_);
}

game::HashPartSink& BattleImages::Record(int slot, std::uint32_t stream) {
	SaveImage& image = slots_.at(static_cast<std::size_t>(slot));
	image.Begin(keepBytes_);
	image.AddStream(stream);
	return image;
}

void BattleImages::Keep(int slot, int tag) {
	kept_.insert_or_assign(tag, slots_.at(static_cast<std::size_t>(slot)));
}

const SaveImage* BattleImages::Kept(int tag) const {
	const auto at = kept_.find(tag);
	return at == kept_.end() || !at->second.Recorded() ? nullptr : &at->second;
}

std::string BattleImages::Describe(int tagA, int tagB) const {
	const SaveImage* a = Kept(tagA);
	const SaveImage* b = Kept(tagB);
	if (!a || !b) return {};
	// Every part of a paired with b's part of the same name and ordinal, then b's parts a lacks.
	const auto find = [](const SaveImage& in, const ImagePart& part) -> std::optional<ImagePart> {
		for (std::size_t i = 0; i < in.Count(); ++i) {
			const ImagePart other = in.Part(i);
			if (other.what == part.what && other.ordinal == part.ordinal) return other;
		}
		return std::nullopt;
	};
	std::string out;
	std::size_t differing = 0;
	const auto note = [&](const ImagePart& part) {
		if (differing++ >= kNamedAtMost) return;
		char line[160];
		std::snprintf(line, sizeof line, "%s%s #%u", out.empty() ? "" : ", ", part.what, part.ordinal);
		out += line;
	};
	for (std::size_t i = 0; i < a->Count(); ++i) {
		const ImagePart part = a->Part(i);
		const std::optional<ImagePart> other = find(*b, part);
		if (!other || other->hash != part.hash) note(part);
	}
	for (std::size_t i = 0; i < b->Count(); ++i) {
		const ImagePart part = b->Part(i);
		if (!find(*a, part)) note(part);
	}
	if (differing > kNamedAtMost) out += " and " + std::to_string(differing - kNamedAtMost) + " more";
	return out;
}

std::vector<ImagePart> BattleImages::Parts(int tag) const {
	const SaveImage* image = Kept(tag);
	return image ? image->Parts() : std::vector<ImagePart>();
}

} // namespace sfxt::battle
