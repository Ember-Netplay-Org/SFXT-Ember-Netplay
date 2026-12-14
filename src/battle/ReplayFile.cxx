// SFxT Ember's replay file: its records (ReplayFile.hxx). The header's JSON is ReplayHeader.cxx's.
#include "battle/ReplayFile.hxx"

#include "ReplaySlots.hxx"

#include <cassert>
#include <limits>
#include <span>
#include <utility>

namespace sfxt::replay {

namespace {

// A replay holds a 1v1's two machines (P1's, P2's): a table of pairs' match is not recorded (ReplayRecording).
constexpr std::size_t kReplayMachines = netplay::kMinMachines;

// The machines of a frame a replay holds: a 1v1's, all of them (a frame of more is never recorded).
template <typename Inputs>
auto ReplayMachines(Inputs& inputs)
{
	assert(inputs.machines == static_cast<int>(kReplayMachines));
	return std::span(inputs.machine).template first<kReplayMachines>();
}

// Beta 17 predates intro skip and rematch. Its runs end after the pad words.
constexpr std::uint32_t kOriginalFormat = static_cast<std::uint32_t>(Format::Pads);
constexpr std::size_t kOriginalRunBytes = 2 + kReplayMachines * (2 * 2);
constexpr std::size_t kRunBytes = kOriginalRunBytes + 1; // decisions

constexpr std::uint8_t kIntroSkipBit = 1u << 0;
constexpr unsigned kRematchShift = 1;

std::uint8_t PackDecisions(const netplay::FrameDecisions& decisions)
{
	return static_cast<std::uint8_t>((decisions.introSkip ? kIntroSkipBit : 0) |
		static_cast<std::uint8_t>(static_cast<unsigned>(decisions.rematch) << kRematchShift));
}

// False: a decision byte this build does not know.
bool UnpackDecisions(std::uint8_t packed, netplay::FrameDecisions* decisions)
{
	const unsigned rematch = (packed >> kRematchShift) & 0x3u;
	if (rematch > static_cast<unsigned>(sf4e::rematch::Win::End)) return false;
	decisions->introSkip = (packed & kIntroSkipBit) != 0;
	decisions->rematch = static_cast<sf4e::rematch::Win>(rematch);
	return true;
}
constexpr std::size_t kCheckpointBytes = 4 + 8;
constexpr std::size_t kRecordFrameBytes = 1 + 4 + 4; // kind, length, CRC
constexpr std::size_t kMostNameBytes = 256;
constexpr std::size_t kMostWhyBytes = 512;

template <class T>
void Put(std::string& out, T value)
{
	for (std::size_t i = 0; i < sizeof(T); ++i) out.push_back(static_cast<char>((value >> (8 * i)) & 0xFF));
}

void PutText(std::string& out, std::string_view text, std::size_t most)
{
	const std::string_view kept = text.substr(0, most);
	Put<std::uint16_t>(out, static_cast<std::uint16_t>(kept.size()));
	out.append(kept);
}

std::uint32_t Crc(std::string_view bytes)
{
	return sf4e::replayslots::Crc32(reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size());
}

std::string Record(RecordKind kind, std::string_view payload)
{
	std::string out;
	out.reserve(kRecordFrameBytes + payload.size());
	Put<std::uint8_t>(out, static_cast<std::uint8_t>(kind));
	Put<std::uint32_t>(out, static_cast<std::uint32_t>(payload.size()));
	out.append(payload);
	Put<std::uint32_t>(out, Crc(out));
	return out;
}

// Little-endian reads from a byte range; a read past its end fails and reads nothing.
class Reader {
public:
	explicit Reader(std::string_view bytes) : bytes_(bytes) {}

	template <class T>
	bool Get(T* value)
	{
		if (Left() < sizeof(T)) return false;
		T read = 0;
		for (std::size_t i = 0; i < sizeof(T); ++i)
			read = static_cast<T>(read | static_cast<T>(static_cast<T>(static_cast<std::uint8_t>(bytes_[at_ + i])) << (8 * i)));
		at_ += sizeof(T);
		*value = read;
		return true;
	}
	bool Signed(int* value)
	{
		std::uint32_t raw = 0;
		if (!Get(&raw)) return false;
		*value = static_cast<std::int32_t>(raw);
		return true;
	}
	bool Bytes(std::size_t size, std::string_view* out)
	{
		if (Left() < size) return false;
		*out = bytes_.substr(at_, size);
		at_ += size;
		return true;
	}
	bool Text(std::size_t most, std::string* out)
	{
		std::uint16_t size = 0;
		std::string_view text;
		if (!Get(&size) || size > most || !Bytes(size, &text)) return false;
		*out = std::string(text);
		return true;
	}
	std::size_t Left() const { return bytes_.size() - at_; }
	std::size_t At() const { return at_; }

private:
	std::string_view bytes_;
	std::size_t at_ = 0;
};

struct RawRecord {
	RecordKind kind{};
	std::string_view payload;
};
enum class RecordRead { Whole, Short, Damaged };

RecordRead ReadRecord(Reader& reader, RawRecord* out)
{
	Reader peek = reader;
	std::uint8_t kind = 0;
	std::uint32_t size = 0;
	if (!peek.Get(&kind) || !peek.Get(&size)) return RecordRead::Short;
	if (size > kMostRecordBytes) return RecordRead::Damaged;
	std::string_view framed;
	if (!reader.Bytes(1 + 4 + size, &framed)) return RecordRead::Short;
	std::uint32_t crc = 0;
	if (!reader.Get(&crc)) return RecordRead::Short;
	if (crc != Crc(framed)) return RecordRead::Damaged;
	*out = {static_cast<RecordKind>(kind), framed.substr(1 + 4)};
	return RecordRead::Whole;
}

const char* ReadSession(const RawRecord& record, Replay* replay)
{
	if (replay->session || !replay->frames.empty()) return "a session record out of order";
	Reader reader(record.payload);
	Session session;
	if (record.kind == RecordKind::Session) {
		std::uint8_t side = 0, delay = 0;
		if (!reader.Get(&side) || !reader.Get(&delay) || side > 1) return "a session record that does not read";
		session.side = side;
		session.inputDelay = delay;
	}
	if (!reader.Text(kMostNameBytes, &session.names[0]) || !reader.Text(kMostNameBytes, &session.names[1]) || reader.Left())
		return "a session record that does not read";
	replay->session = std::move(session);
	return nullptr;
}

const char* ReadFrames(std::string_view payload, Replay* replay)
{
	Reader reader(payload);
	const auto runBytes = replay->format == Format::Pads ? kOriginalRunBytes : kRunBytes;
	std::uint32_t first = 0, runs = 0;
	if (!reader.Get(&first) || !reader.Get(&runs) || runs > kMostRecordBytes / runBytes || reader.Left() != runs * runBytes)
		return "a frames record that does not read";
	if (first != replay->frames.size()) return "a frames record that does not go on from the one before";
	for (std::uint32_t run = 0; run < runs; ++run) {
		std::uint16_t count = 0;
		netplay::FrameRecord frame;
		reader.Get(&count);
		for (netplay::SfxtInput& machine : ReplayMachines(frame.inputs)) {
			reader.Get(&machine.pad[0]);
			reader.Get(&machine.pad[1]);
		}
		if (replay->format == Format::Decisions) {
			std::uint8_t packed = 0;
			reader.Get(&packed);
			if (!UnpackDecisions(packed, &frame.decisions)) return "a frames record with a decision this build does not know";
		}
		if (count == 0) return "a frames record with an empty run";
		if (replay->frames.size() + count > kMostFrames) return "more frames than a replay holds";
		replay->frames.insert(replay->frames.end(), count, frame);
	}
	return nullptr;
}

const char* ReadCheckpoints(std::string_view payload, Replay* replay)
{
	Reader reader(payload);
	std::uint32_t count = 0;
	if (!reader.Get(&count) || count > kMostRecordBytes / kCheckpointBytes || reader.Left() != count * kCheckpointBytes)
		return "a checkpoints record that does not read";
	for (std::uint32_t i = 0; i < count; ++i) {
		netplay::Checkpoint checkpoint;
		reader.Signed(&checkpoint.frame);
		reader.Get(&checkpoint.hash);
		const int after = replay->checkpoints.empty() ? 0 : replay->checkpoints.back().frame;
		if (checkpoint.frame <= after || static_cast<std::size_t>(checkpoint.frame) > replay->frames.size())
			return "a checkpoint out of order or past the frames";
		replay->checkpoints.push_back(checkpoint);
	}
	return nullptr;
}

const char* ReadResult(std::string_view payload, Replay* replay)
{
	Reader reader(payload);
	Result result;
	if (!reader.Signed(&result.stateFrame) || !reader.Signed(&result.confirmedInput) || !reader.Signed(&result.winnerSide) ||
		!reader.Signed(&result.roundsWon[0]) || !reader.Signed(&result.roundsWon[1]) || reader.Left() || result.winnerSide < -1 ||
		result.winnerSide > 1)
		return "a result record that does not read";
	// One per game, in the order the games ended.
	const int after = replay->games.empty() ? -1 : replay->games.back().stateFrame;
	if (result.stateFrame <= after) return "a result out of order";
	replay->games.push_back(result);
	return nullptr;
}

const char* ReadEnd(std::string_view payload, Replay* replay)
{
	Reader reader(payload);
	std::uint8_t kind = 0;
	End end;
	if (!reader.Get(&kind) || !reader.Text(kMostWhyBytes, &end.why) || reader.Left() || kind < static_cast<std::uint8_t>(EndKind::Finished) ||
		kind > static_cast<std::uint8_t>(EndKind::Cut))
		return "an end record that does not read";
	end.kind = static_cast<EndKind>(kind);
	replay->end = std::move(end);
	return nullptr;
}

// One record after the header into the replay; why it does not fit, or null.
const char* Apply(const RawRecord& record, Replay* replay)
{
	if (replay->end) return "a record after the end";
	switch (record.kind) {
	case RecordKind::Header: return "a second header";
	case RecordKind::Session:
	case RecordKind::Spectated: return ReadSession(record, replay);
	case RecordKind::Frames: return ReadFrames(record.payload, replay);
	case RecordKind::Checkpoints: return ReadCheckpoints(record.payload, replay);
	case RecordKind::Result: return ReadResult(record.payload, replay);
	case RecordKind::End: return ReadEnd(record.payload, replay);
	}
	return nullptr; // a kind a later build added: skipped
}

bool Refuse(std::string* error, std::string why)
{
	if (error) *error = std::move(why);
	return false;
}

} // namespace

const char* Name(EndKind kind)
{
	switch (kind) {
	case EndKind::Finished: return "finished";
	case EndKind::Failed: return "failed";
	case EndKind::Left: return "left";
	case EndKind::Cut: return "cut";
	}
	return "?";
}

bool EndedEarly(const Replay& replay)
{
	return !replay.end || replay.end->kind != EndKind::Finished;
}

std::optional<std::string> Unplayable(const Replay& replay, const Copy& here)
{
	const Copy& recorded = replay.header.copy;
	// The archive contains inputs, not a memory image. Watch constructs new
	// native tracks and snapshots on this copy; old rollback layouts are metadata.
	if (recorded.data != here.data) return "it was recorded on other game data (" + recorded.data + "; this copy has " + here.data + ")";
	if (recorded.exe != here.exe) return "it was recorded on the game's " + recorded.exe + " exe (this copy runs " + here.exe + ")";
	if (replay.frames.empty()) return "it has no frames";
	return std::nullopt;
}

std::string EncodeStart(const Header& header)
{
	std::string out(kMagic, sizeof(kMagic));
	Put<std::uint32_t>(out, kFormat);
	out += Record(RecordKind::Header, HeaderJson(header));
	return out;
}

std::string EncodeSession(const Session& session)
{
	std::string payload;
	if (session.side) {
		Put<std::uint8_t>(payload, static_cast<std::uint8_t>(*session.side));
		Put<std::uint8_t>(payload, static_cast<std::uint8_t>(session.inputDelay));
	}
	for (const std::string& name : session.names) PutText(payload, name, kMostNameBytes);
	return Record(session.side ? RecordKind::Session : RecordKind::Spectated, payload);
}

std::string EncodeFrames(int first, std::span<const netplay::FrameRecord> frames)
{
	// Runs of equal frames: held buttons and the frames whose inputs the game ignores are long runs.
	std::string runs;
	std::uint32_t runCount = 0;
	for (std::size_t at = 0; at < frames.size();) {
		std::size_t end = at + 1;
		while (end < frames.size() && end - at < (std::numeric_limits<std::uint16_t>::max)() && frames[at] == frames[end]) ++end;
		Put<std::uint16_t>(runs, static_cast<std::uint16_t>(end - at));
		for (const netplay::SfxtInput& machine : ReplayMachines(frames[at].inputs)) {
			Put<std::uint16_t>(runs, machine.pad[0]);
			Put<std::uint16_t>(runs, machine.pad[1]);
		}
		Put<std::uint8_t>(runs, PackDecisions(frames[at].decisions));
		++runCount;
		at = end;
	}
	std::string payload;
	Put<std::uint32_t>(payload, static_cast<std::uint32_t>(first));
	Put<std::uint32_t>(payload, runCount);
	payload += runs;
	return Record(RecordKind::Frames, payload);
}

std::string EncodeCheckpoints(std::span<const netplay::Checkpoint> checkpoints)
{
	std::string payload;
	Put<std::uint32_t>(payload, static_cast<std::uint32_t>(checkpoints.size()));
	for (const netplay::Checkpoint& checkpoint : checkpoints) {
		Put<std::uint32_t>(payload, static_cast<std::uint32_t>(checkpoint.frame));
		Put<std::uint64_t>(payload, checkpoint.hash);
	}
	return Record(RecordKind::Checkpoints, payload);
}

std::string EncodeResult(const Result& result)
{
	std::string payload;
	for (const int value : {result.stateFrame, result.confirmedInput, result.winnerSide, result.roundsWon[0], result.roundsWon[1]})
		Put<std::uint32_t>(payload, static_cast<std::uint32_t>(value));
	return Record(RecordKind::Result, payload);
}

std::string EncodeEnd(const End& end)
{
	std::string payload;
	Put<std::uint8_t>(payload, static_cast<std::uint8_t>(end.kind));
	PutText(payload, end.why, kMostWhyBytes);
	return Record(RecordKind::End, payload);
}

bool Decode(std::string_view bytes, Replay* out, std::string* error)
{
	*out = Replay{};
	Reader reader(bytes);
	std::string_view magic;
	std::uint32_t format = 0;
	if (!reader.Bytes(sizeof(kMagic), &magic) || magic != std::string_view(kMagic, sizeof(kMagic)))
		return Refuse(error, "not an SFxT Ember replay");
	if (!reader.Get(&format)) return Refuse(error, "cut short before its format");
	if (format != kFormat && format != kOriginalFormat)
		return Refuse(error, "replay format " + std::to_string(format) + " (this build reads " +
			std::to_string(kOriginalFormat) + " and " + std::to_string(kFormat) + ")");
	out->format = static_cast<Format>(format);
	RawRecord first;
	if (ReadRecord(reader, &first) != RecordRead::Whole || first.kind != RecordKind::Header)
		return Refuse(error, "no whole header record");
	if (!HeaderFromJson(first.payload, &out->header)) return Refuse(error, "a header this build does not read");
	while (reader.Left()) {
		const std::size_t at = reader.At();
		RawRecord record;
		const char* why = nullptr;
		switch (ReadRecord(reader, &record)) {
		case RecordRead::Short: why = "the file ends inside a record"; break;
		case RecordRead::Damaged: why = "a damaged record"; break;
		case RecordRead::Whole: why = Apply(record, out); break;
		}
		if (why) {
			out->stopped = std::string(why) + " at byte " + std::to_string(at);
			return true;
		}
	}
	return true;
}

} // namespace sfxt::replay
