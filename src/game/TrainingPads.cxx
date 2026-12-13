// The Training battle's pads for Ember's lab (TrainingPads.hxx).
#include "TrainingPads.hxx"

#include "Setting.hxx"

#include <cstring>

namespace sfxt::game {

namespace {

// The battle System's live Setting: a shared_ptr's object (S 0x8314F0, `mov [eax+0xC],ecx`).
constexpr std::size_t kSystemSetting = 0x0C;


template <class T> T At(const std::uint8_t* object, std::size_t offset) {
	T value;
	std::memcpy(&value, object + offset, sizeof value);
	return value;
}

std::uint8_t* PlayerRecord(const std::uint8_t* live, int player) {
	const setting::Records players = setting::RecordsAt(live, setting::kPlayers, setting::kPlayerRecord);
	if (player < 0 || player >= players.count) return nullptr;
	return players.first + static_cast<std::size_t>(player) * setting::kPlayerRecord;
}


} // namespace


std::uint8_t* LiveSetting(void* system) {
	return system ? At<std::uint8_t*>(static_cast<const std::uint8_t*>(system), kSystemSetting) : nullptr;
}

std::optional<TrainingSlots> ReadTrainingSlots(const std::uint8_t* live) {
	if (!live) return std::nullopt;
	const setting::Records charas = setting::RecordsAt(live, setting::kCharas, setting::kCharaRecord);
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
