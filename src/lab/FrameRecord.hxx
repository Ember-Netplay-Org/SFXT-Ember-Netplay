#pragma once

// lab/FrameRecord: the reference run's per-frame record (docs/design/EMBER_DETERMINISM.md). Two processes that play the
// same lab battle (same exe, game data, picks, stage, bot and battle seed) must save the same Peers-scope state on every
// frame; a synctest compares within one process and cannot see what only differs between two. Under SFXT_LAB_FRAMES the
// lab writes, for the first save of every battle frame, what tools/refdiff.py aligns across two runs:
//
//   f <frame> <ignored 0|1> <pads|-> <stream> <clock> <local> <peers>
//   p <frame> <L|P> <part>=<entries>/<stale>/<sum> ...
//   e <frame> <L|P> <part>#<ordinal>=<hash> ...           (SFXT_LAB_FRAMES=2 only)
//
// `frame` is the state frame (GGPO's: the state before input `frame`); `pads` the pads the update before it was fed, as
// the battle read them (BattleInputs: zero on an ignored frame), every machine's pad[0] in hex, comma-separated, or `-` for
// frame 0; `ignored` whether the frame starting from this state ignores the inputs; `stream` the sim RNG stream after
// the update (hex), `clock` the frame key's spawn clock (the save's key hi, decimal); `local` and `peers` the two scopes'
// hashes (GameBattle::HashSlot). A `p` line lists every part the hash folds in, in the order first met: a memento ring
// class (its mask table name) or a gap list row (BattleExtras' Describe), spaces as `_`, with the count of entries, the
// count of stale ones and the sum of their hashes (hex): exactly what the scope's hash folds per class, so the sums are
// independent of the order objects are met in. An `e` line lists each entry's own hash in the order met (ordinal: its
// place among the part's entries). Lines starting `#` are comments (the header).
//
// SFXT_LAB_FRAME_DUMPS=<a>-<b>[,...] also writes both scopes' hashed bytes of each saved frame in those ranges as state
// dumps (lab/StateDump): `<data dir>/ref-<battle>-<frame>-local.txt` and `-peers.txt`.
//
// Every kSeedAuditEvery-th recorded frame the record also checks E9's table against a scan of the live objects
// (lab/SeedAudit), its findings in the log.
//
// The file is `<data dir>/frames-<battle>.txt`, one per lab battle of the process. The record hashes each recorded save
// twice more (both scopes, with parts): lab only. Game thread only.

#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "battle/GameBattle.hxx"
#include "lab/SeedAudit.hxx"
#include "netplay/NetplayLog.hxx"
#include "netplay/SfxtInput.hxx"

namespace sfxt::lab {

// One part's contribution to a scope's hash, as a `p` line lists it.
struct PartSum {
	const char* what; // static: a ring class or gap row name
	std::uint32_t entries = 0, stale = 0;
	std::uint64_t sum = 0;
};
// What an `f` line says.
struct FrameFacts {
	int frame = 0;
	bool ignored = false;
	std::optional<netplay::FrameInputs> fed; // none for frame 0
	std::uint32_t stream = 0;
	std::int32_t clock = 0;
	std::uint64_t local = 0, peers = 0;
};

// The record's lines, each ending in '\n' (tests/lab/frame_record_test.cxx; tools/refdiff.py reads them).
std::string FrameLine(const FrameFacts& facts);
std::string PartsLine(int frame, char scope, std::span<const PartSum> parts);
// Each part as `<name>#<ordinal>[@<owner vftable>+<offset>]=<hash>` (a gap region names its owner).
std::string EntriesLine(int frame, char scope, std::span<const battle::ImagePart> entries);
// What a `p` line lists for one scope's image: each part name's entries, stale entries and hash sum, in the order met.
void SumParts(std::span<const battle::ImagePart> entries, std::vector<PartSum>& sums);

class FrameRecord {
public:
	static constexpr int kSeedAuditEvery = 10;

	// detail 1: f and p lines; 2: e lines too. `dumps`: battle frame ranges, inclusive.
	FrameRecord(battle::GameBattle& game, std::filesystem::path dataDir, int detail, std::vector<std::pair<int, int>> dumps,
	            netplay::LogSink log);

	// A lab battle starts (before its first save): its file is opened, with `header` as its first comment.
	void Begin(unsigned battle, const std::string& header);
	// The update about to run is fed `inputs` (as the battle reads them).
	void Fed(const netplay::FrameInputs& inputs) { fed_ = inputs; }
	// Slot `slot` now holds the save of `frame`. The first save of each frame is recorded; a replay's later ones are not.
	void Saved(int slot, int frame);
	// The battle is over: the file is closed and its size logged.
	void End();

private:
	// One scope's image of the recorded save, and its parts and sums as the lines list them.
	struct Scope {
		battle::SaveImage image;
		std::vector<battle::ImagePart> parts;
		std::vector<PartSum> sums;
	};
	std::uint64_t Hash(int slot, netplay::HashScope which, Scope& scope, bool keepBytes);
	void Dump(int frame, const char* label, const Scope& scope) const;
	bool Dumps(int frame) const;

	battle::GameBattle& game_;
	std::filesystem::path dataDir_;
	int detail_;
	std::vector<std::pair<int, int>> dumps_;
	netplay::LogSink log_;
	std::ofstream file_;
	std::filesystem::path path_;
	unsigned battle_ = 0;
	int recorded_ = -1; // the newest frame recorded
	std::optional<netplay::FrameInputs> fed_;
	std::string line_;
	Scope local_, peers_;
	SeedAudit seeds_;
};

} // namespace sfxt::lab
