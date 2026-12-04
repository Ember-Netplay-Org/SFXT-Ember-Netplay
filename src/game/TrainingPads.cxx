// The Training battle's pads for Ember's lab (TrainingPads.hxx).
#include "TrainingPads.hxx"

#include "GameLog.hxx"
#include "Setting.hxx"

#include <cstring>

namespace sfxt::game {

namespace {

// The battle System's live Setting: a shared_ptr's object (S 0x8314F0, `mov [eax+0xC],ecx`).
constexpr std::size_t kSystemSetting = 0x0C;

using PlaybackFn = void*(__thiscall*)(std::uint32_t* words, void* replayDirector);

struct Pads {
	void* playback = nullptr; // the trampoline once HookSet commits
	PadsOwner owner = nullptr;
};
Pads& P() {
	static Pads pads;
	return pads;
}

template <class T> T At(const std::uint8_t* object, std::size_t offset) {
	T value;
	std::memcpy(&value, object + offset, sizeof value);
	return value;
}

// A vector of the Setting: its records' first byte and their count.
struct Records {
	std::uint8_t* first = nullptr;
	int count = 0;
};
Records VectorAt(const std::uint8_t* live, std::size_t offset, std::size_t record) {
	auto* begin = At<std::uint8_t*>(live, offset);
	auto* end = At<std::uint8_t*>(live, offset + 4);
	if (!begin || end < begin) return {};
	return {begin, static_cast<int>(static_cast<std::size_t>(end - begin) / record)};
}

std::uint8_t* PlayerRecord(const std::uint8_t* live, int player) {
	const Records players = VectorAt(live, setting::kPlayers, setting::kPlayerRecord);
	if (player < 0 || player >= players.count) return nullptr;
	return players.first + static_cast<std::size_t>(player) * setting::kPlayerRecord;
}

void* __fastcall PlaybackDetour(std::uint32_t* words, void*, void* replayDirector) {
	Pads& p = P();
	void* result = reinterpret_cast<PlaybackFn>(p.playback)(words, replayDirector);
	if (p.owner) {
		PadWords frame;
		std::memcpy(frame.data(), words, sizeof frame);
		p.owner(frame);
		std::memcpy(words, frame.data(), sizeof frame);
	}
	return result;
}

} // namespace

void SetPadsOwner(PadsOwner owner) {
	P().owner = owner;
}

void InstallTrainingPads(HookSet& hooks, const BattleAddresses& addresses, const void* image) {
	const Code& code = addresses.training.padsPlayback;
	if (!code.Present()) {
		GameLog("training: the director's pad playback is not in this exe's table: no Ember lab");
		return;
	}
	P().playback = Resolve(code.va, image);
	hooks.Attach(&P().playback, reinterpret_cast<void*>(&PlaybackDetour), "training.padsPlayback", code.prologue);
}

std::uint8_t* LiveSetting(void* system) {
	return system ? At<std::uint8_t*>(static_cast<const std::uint8_t*>(system), kSystemSetting) : nullptr;
}

std::optional<TrainingSlots> ReadTrainingSlots(const std::uint8_t* live) {
	if (!live) return std::nullopt;
	const Records charas = VectorAt(live, setting::kCharas, setting::kCharaRecord);
	if (charas.count < 4) return std::nullopt;
	const auto slotOf = [&](int chara) {
		const int player = At<std::int32_t>(charas.first, static_cast<std::size_t>(chara) * setting::kCharaRecord + setting::kCharaPlayer);
		return player >= 0 && player < kPadSlots && PlayerRecord(live, player) ? player : -1;
	};
	TrainingSlots slots{slotOf(0), {slotOf(2), slotOf(3)}};
	if (slots.player < 0 || slots.dummy[0] < 0 || slots.dummy[1] < 0) return std::nullopt;
	return slots;
}

std::optional<PlayerControl> ReadControl(const std::uint8_t* live, int player) {
	const std::uint8_t* record = live ? PlayerRecord(live, player) : nullptr;
	if (!record) return std::nullopt;
	return PlayerControl{At<std::int32_t>(record, setting::kPlayerKind), At<std::int32_t>(record, setting::kPlayerDevice)};
}

bool WriteControl(std::uint8_t* live, int player, const PlayerControl& control) {
	std::uint8_t* record = live ? PlayerRecord(live, player) : nullptr;
	if (!record) return false;
	std::memcpy(record + setting::kPlayerKind, &control.kind, sizeof control.kind);
	std::memcpy(record + setting::kPlayerDevice, &control.device, sizeof control.device);
	return true;
}

int ReadDummyAction(const std::uint8_t* live) {
	return live ? At<std::int32_t>(live, setting::kDummyAction) : -1;
}

} // namespace sfxt::game
