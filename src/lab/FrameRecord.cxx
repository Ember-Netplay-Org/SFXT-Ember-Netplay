#include "lab/FrameRecord.hxx"

#include <algorithm>
#include <cinttypes>
#include <cstdio>
#include <float.h>
#include <xmmintrin.h>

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
		for (int m = 0; m < f.fed->machines; ++m) Appendf(out, m ? ",%04x" : "%04x", f.fed->machine[static_cast<std::size_t>(m)].pad[0]);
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

std::string EntriesLine(int frame, char scope, std::span<const battle::ImagePart> entries) {
	std::string out;
	Appendf(out, "e %d %c", frame, scope);
	for (const battle::ImagePart& e : entries) {
		out += ' ';
		AppendName(out, e.what);
		Appendf(out, "#%u", e.ordinal);
		if (e.owner) Appendf(out, "@%X+%X", static_cast<unsigned>(e.owner->vtable), e.owner->offset);
		Appendf(out, "=%016" PRIx64, e.hash);
	}
	out += '\n';
	return out;
}

void SumParts(std::span<const battle::ImagePart> entries, std::vector<PartSum>& sums) {
	sums.clear();
	for (const battle::ImagePart& e : entries) {
		auto sum = std::find_if(sums.begin(), sums.end(), [&](const PartSum& p) { return p.what == e.what; });
		if (sum == sums.end()) sum = sums.insert(sums.end(), PartSum{e.what});
		if (e.stale) {
			++sum->stale;
		} else {
			++sum->entries;
			sum->sum += e.hash;
		}
	}
}

FrameRecord::FrameRecord(battle::GameBattle& game, std::filesystem::path dataDir, int detail,
                         std::vector<std::pair<int, int>> dumps, netplay::LogSink log)
	: game_(game), dataDir_(std::move(dataDir)), detail_(detail), dumps_(std::move(dumps)), log_(log),
	  local_{game.NewImage(), {}, {}}, peers_{game.NewImage(), {}, {}}, seeds_(std::move(log)) {
	local_.image.Reserve(!dumps_.empty());
	peers_.image.Reserve(!dumps_.empty());
}

void FrameRecord::Begin(unsigned battle, const std::string& header) {
	End();
	battle_ = battle;
	recorded_ = -1;
	fed_.reset();
	seeds_.Begin();
	path_ = dataDir_ / ("frames-" + std::to_string(battle) + ".txt");
	file_.open(path_, std::ios::binary | std::ios::trunc);
	if (!file_) {
		netplay::Logf(log_, "lab: frame record %s NOT opened: the battle is not recorded", path_.filename().string().c_str());
		return;
	}
	file_ << "# sfxt frame record 1: " << header << '\n';
	// The game thread's floating-point state as the battle starts: two processes that disagree here can round the same
	// float math differently (the camera's 1-ULP sin/cos between Windows and Wine, EMBER_DETERMINISM.md section 7).
	const unsigned x87 = _control87(0, 0), mxcsr = _mm_getcsr();
	netplay::Logf(log_, "lab: battle %u starts with x87 control %08x (precision %s, rounding %u), MXCSR %08x", battle, x87,
	              (x87 & _MCW_PC) == _PC_24 ? "24-bit" : (x87 & _MCW_PC) == _PC_53 ? "53-bit" : "64-bit", (x87 & _MCW_RC) >> 8, mxcsr);
}

bool FrameRecord::Dumps(int frame) const {
	return std::any_of(dumps_.begin(), dumps_.end(), [&](const auto& r) { return frame >= r.first && frame <= r.second; });
}

std::uint64_t FrameRecord::Hash(int slot, netplay::HashScope which, Scope& scope, bool keepBytes) {
	scope.image.Begin(keepBytes);
	const std::uint64_t hash = game_.HashSlotParts(slot, which, &scope.image);
	scope.parts.clear();
	for (std::size_t i = 0; i < scope.image.Count(); ++i) scope.parts.push_back(scope.image.Part(i));
	SumParts(scope.parts, scope.sums);
	return hash;
}

void FrameRecord::Saved(int slot, int frame) {
	if (!file_.is_open() || frame <= recorded_) return;
	recorded_ = frame;
	const bool dump = Dumps(frame);
	FrameFacts facts;
	facts.frame = frame;
	facts.ignored = game_.InputsIgnored();
	if (frame > 0) facts.fed = fed_;
	facts.stream = game_.SavedStream(slot);
	facts.clock = static_cast<std::int32_t>(game_.SavedKey(slot).hi);
	facts.local = Hash(slot, netplay::HashScope::Local, local_, dump);
	facts.peers = Hash(slot, netplay::HashScope::Peers, peers_, dump);
	line_ = FrameLine(facts);
	line_ += PartsLine(frame, 'L', local_.sums);
	line_ += PartsLine(frame, 'P', peers_.sums);
	if (detail_ >= 2) {
		line_ += EntriesLine(frame, 'L', local_.parts);
		line_ += EntriesLine(frame, 'P', peers_.parts);
	}
	file_.write(line_.data(), static_cast<std::streamsize>(line_.size()));
	file_.flush(); // a lab process is ended from outside: every recorded frame is on disk
	if (dump) {
		Dump(frame, "local", local_);
		Dump(frame, "peers", peers_);
	}
	if (frame % kSeedAuditEvery == 0) seeds_.Audit(game_.View(), frame);
}

void FrameRecord::Dump(int frame, const char* label, const Scope& scope) const {
	const std::filesystem::path path =
		dataDir_ / ("ref-" + std::to_string(battle_) + "-" + std::to_string(frame) + "-" + label + ".txt");
	if (!WriteTextFile(path, FormatStateDump(frame, label, scope.parts)))
		netplay::Logf(log_, "lab: frame dump %s NOT written", path.filename().string().c_str());
}

void FrameRecord::End() {
	if (!file_.is_open()) return;
	seeds_.End();
	file_.close();
	netplay::Logf(log_, "lab: frame record %s: frames 0..%d", path_.filename().string().c_str(), recorded_);
}

} // namespace sfxt::lab
