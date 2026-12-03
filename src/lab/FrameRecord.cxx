#include "lab/FrameRecord.hxx"

#include <algorithm>
#include <cinttypes>
#include <cstdio>

#include "lab/StateDump.hxx"

namespace sfxt::lab {
namespace {

// A part's name as one token: spaces become '_'.
void AppendName(std::string& out, const char* what) {
	for (const char* c = what; *c; ++c) out += *c == ' ' ? '_' : *c;
}

void Appendf(std::string& out, const char* format, auto... args) {
	char text[64];
	const int n = std::snprintf(text, sizeof text, format, args...);
	if (n > 0) out.append(text, std::min(static_cast<std::size_t>(n), sizeof text - 1));
}

} // namespace

std::string FrameLine(const FrameFacts& f) {
	std::string out;
	Appendf(out, "f %d %d ", f.frame, f.ignored ? 1 : 0);
	if (!f.fed) {
		out += '-';
	} else {
		for (std::size_t m = 0; m < f.fed->machine.size(); ++m) Appendf(out, m ? ",%04x" : "%04x", f.fed->machine[m].pad[0]);
	}
	Appendf(out, " %08x %d", f.stream, f.clock);
	Appendf(out, " %016" PRIx64, f.local);
	Appendf(out, " %016" PRIx64 "\n", f.peers);
	return out;
}

std::string PartsLine(int frame, char scope, std::span<const PartSum> parts) {
	std::string out;
	Appendf(out, "p %d %c", frame, scope);
	for (const PartSum& p : parts) {
		out += ' ';
		AppendName(out, p.what);
		Appendf(out, "=%u/%u/%016" PRIx64, p.entries, p.stale, p.sum);
	}
	out += '\n';
	return out;
}

std::string EntriesLine(int frame, char scope, std::span<const EntryHash> entries) {
	std::string out;
	Appendf(out, "e %d %c", frame, scope);
	for (const EntryHash& e : entries) {
		out += ' ';
		AppendName(out, e.what);
		Appendf(out, "#%u", e.ordinal);
		if (e.owner) Appendf(out, "@%X+%X", static_cast<unsigned>(e.owner->vtable), e.owner->offset);
		Appendf(out, "=%016" PRIx64, e.hash);
	}
	out += '\n';
	return out;
}

// One scope's hash of a save, part by part: the sums a `p` line lists, each entry's hash, and (for a dump) its bytes.
class FrameRecord::Scope final : public game::HashPartSink {
public:
	Scope(const battle::GameBattle& game, bool keepBytes) : game_(game), keepBytes_(keepBytes) {}

	std::vector<PartSum> sums;
	std::vector<EntryHash> entries;

	// The parts with their kept bytes, as a state dump lists them.
	std::vector<battle::ImagePart> Parts() const {
		std::vector<battle::ImagePart> parts;
		for (std::size_t i = 0; i < entries.size(); ++i)
			parts.push_back({entries[i].what, entries[i].ordinal, entries[i].hash, kept_[i].ranges, kept_[i].bytes});
		return parts;
	}

private:
	struct Kept {
		std::vector<game::ByteRange> ranges;
		std::vector<std::uint8_t> bytes;
	};

	void Memento(std::size_t ringClass, std::uint64_t hash, std::span<const std::uint8_t> bytes,
	             std::span<const game::ByteRange> hashed) override {
		const char* name = game_.RingClassName(ringClass);
		Add(name ? name : "memento of a class with no mask row", hash, bytes.empty(), bytes, hashed);
	}
	void Region(const game::ExtraRegion& region, std::uint64_t hash, std::span<const std::uint8_t> bytes,
	            std::span<const game::ByteRange> hashed) override {
		Add(game::Describe(region.part), hash, false, bytes, hashed);
		RegionOwner& owner = entries.back().owner.emplace();
		if (!region.owner) return;
		owner.vtable = region.ownerVtable - reinterpret_cast<std::uintptr_t>(game::MainImage()) + game::kPreferredBase;
		owner.offset = static_cast<std::uint32_t>(region.at - static_cast<const std::uint8_t*>(region.owner));
	}
	// A vectors part: its digests ({offset, bytes, hash} per vector) as its bytes, so a diff names the vector.
	void Contents(std::size_t ringClass, std::uint64_t hash, std::span<const game::VectorDigest> vectors,
	              std::span<const std::span<const std::uint8_t>>) override {
		const char* name = game_.RingClassVectorsName(ringClass);
		const std::span<const std::uint8_t> bytes(reinterpret_cast<const std::uint8_t*>(vectors.data()), vectors.size_bytes());
		const game::ByteRange whole{0, static_cast<std::uint32_t>(bytes.size())};
		Add(name ? name : "vectors of a class with no mask row", hash, false, bytes, {&whole, 1});
	}
	void Add(const char* what, std::uint64_t hash, bool stale, std::span<const std::uint8_t> bytes,
	         std::span<const game::ByteRange> hashed) {
		auto sum = std::find_if(sums.begin(), sums.end(), [&](const PartSum& p) { return p.what == what; });
		if (sum == sums.end()) sum = sums.insert(sums.end(), PartSum{what});
		entries.push_back({what, sum->entries + sum->stale, hash});
		if (stale) {
			++sum->stale;
		} else {
			++sum->entries;
			sum->sum += hash;
		}
		if (!keepBytes_) return;
		Kept& kept = kept_.emplace_back();
		for (const game::ByteRange& r : hashed) {
			kept.ranges.push_back(r);
			kept.bytes.insert(kept.bytes.end(), bytes.begin() + r.begin, bytes.begin() + r.end);
		}
	}

	const battle::GameBattle& game_;
	bool keepBytes_;
	std::vector<Kept> kept_;
};

FrameRecord::FrameRecord(battle::GameBattle& game, std::filesystem::path dataDir, int detail,
                         std::vector<std::pair<int, int>> dumps, netplay::LogSink log)
	: game_(game), dataDir_(std::move(dataDir)), detail_(detail), dumps_(std::move(dumps)), log_(std::move(log)) {}

void FrameRecord::Begin(unsigned battle, const std::string& header) {
	End();
	battle_ = battle;
	recorded_ = -1;
	fed_.reset();
	path_ = dataDir_ / ("frames-" + std::to_string(battle) + ".txt");
	file_.open(path_, std::ios::binary | std::ios::trunc);
	if (!file_) {
		netplay::Logf(log_, "lab: frame record %s NOT opened: the battle is not recorded", path_.filename().string().c_str());
		return;
	}
	file_ << "# sfxt frame record 1: " << header << '\n';
}

bool FrameRecord::Dumps(int frame) const {
	return std::any_of(dumps_.begin(), dumps_.end(), [&](const auto& r) { return frame >= r.first && frame <= r.second; });
}

void FrameRecord::Saved(int slot, int frame) {
	if (!file_.is_open() || frame <= recorded_) return;
	recorded_ = frame;
	const bool dump = Dumps(frame);
	Scope local(game_, dump), peers(game_, dump);
	FrameFacts facts;
	facts.frame = frame;
	facts.ignored = game_.InputsIgnored();
	if (frame > 0) facts.fed = fed_;
	facts.stream = game_.SavedStream(slot);
	facts.clock = static_cast<std::int32_t>(game_.SavedKey(slot).hi);
	facts.local = game_.HashSlotParts(slot, netplay::HashScope::Local, &local);
	facts.peers = game_.HashSlotParts(slot, netplay::HashScope::Peers, &peers);
	line_ = FrameLine(facts);
	line_ += PartsLine(frame, 'L', local.sums);
	line_ += PartsLine(frame, 'P', peers.sums);
	if (detail_ >= 2) {
		line_ += EntriesLine(frame, 'L', local.entries);
		line_ += EntriesLine(frame, 'P', peers.entries);
	}
	file_.write(line_.data(), static_cast<std::streamsize>(line_.size()));
	file_.flush(); // a lab process is ended from outside: every recorded frame is on disk
	if (dump) {
		Dump(frame, "local", local);
		Dump(frame, "peers", peers);
	}
}

void FrameRecord::Dump(int frame, const char* label, const Scope& scope) const {
	const std::vector<battle::ImagePart> parts = scope.Parts();
	const std::filesystem::path path =
		dataDir_ / ("ref-" + std::to_string(battle_) + "-" + std::to_string(frame) + "-" + label + ".txt");
	if (!WriteTextFile(path, FormatStateDump(frame, label, parts)))
		netplay::Logf(log_, "lab: frame dump %s NOT written", path.filename().string().c_str());
}

void FrameRecord::End() {
	if (!file_.is_open()) return;
	file_.close();
	netplay::Logf(log_, "lab: frame record %s: frames 0..%d", path_.filename().string().c_str(), recorded_);
}

} // namespace sfxt::lab
