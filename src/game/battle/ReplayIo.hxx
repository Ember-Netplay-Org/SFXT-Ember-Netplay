#pragma once

// Game-owned ReplayIO (Steam 80D510 / Community 808310). Each player has
// five inline tracks. Only Ready through Finish consumes a track; the game's
// codec emits at most one three-byte token per sample including its final flush.

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace sfxt::game {

class ReplayIo final {
public:
	explicit ReplayIo(const std::uint8_t* io) : io_(const_cast<std::uint8_t*>(io)) {}
	static constexpr unsigned kCapacity = 30720 / 3;

	bool Idle() const {
		if (io_ == nullptr) return true;
		for (int slot = 0; slot < 4; ++slot)
			if (State(slot) != 0) return false;
		return true;
	}

	// Only when every slot plays the same round (<5). Else -1.
	int PlayingRound() const {
		if (io_ == nullptr) return -1;
		int round = -1;
		for (int slot = 0; slot < 4; ++slot) {
			if (State(slot) != 2) return -1;
			const std::uint32_t r = Round(slot);
			if (r >= 5) return -1;
			if (round < 0) round = static_cast<int>(r);
			else if (static_cast<int>(r) != round) return -1;
		}
		return round;
	}

	// Validates, records via the game's own vftable, and returns that all four slots moved to record state.
	bool Begin(int round, unsigned frames) const {
		if (io_ == nullptr || round < 0 || round > 4 || frames < 1 || frames > kCapacity) return false;
		const std::uint32_t need = 3u * frames;
		for (int slot = 0; slot < 4; ++slot) {
			const Track track = TrackOf(slot, round);
			if (track.buffer == 0 || track.capacity < need) return false;
		}
		Select({0, 15, static_cast<unsigned>(round)});
		for (int slot = 0; slot < 4; ++slot)
			if (State(slot) != 1) return false;
		return true;
	}

	// One frame, one token per slot: vf8(this, slot, pads[slot]).
	void Append(const std::array<std::uint16_t, 4>& pads) const {
		using Write = void(__thiscall*)(void*, int, std::uint32_t);
		const auto append = reinterpret_cast<Write>(Table()[8]);
		for (int slot = 0; slot < 4; ++slot) append(io_, slot, pads[static_cast<std::size_t>(slot)]);
	}

	// Plays from the recorded tracks; checks counts, plays, then confirms the game reports that round.
	bool Play(int round, unsigned frames) const {
		Stop();
		for (int slot = 0; slot < 4; ++slot)
			if (TrackOf(slot, round).count != frames) return false;
		Select({1, 15, static_cast<unsigned>(round)});
		return PlayingRound() == round;
	}

	void Stop() const {
		if (!Idle()) reinterpret_cast<void(__thiscall*)(void*)>(Table()[7])(io_);
	}

private:
	struct Config {
		unsigned operation;
		unsigned mask;
		unsigned round;
	};

	struct Track {
		std::uint32_t buffer;
		std::uint32_t capacity;
		std::uint32_t count;
	};

	static constexpr std::size_t kSlotOffset = 0x10;
	static constexpr std::size_t kSlotStride = 0x94;
	static constexpr std::size_t kStateOffset = 0x8c;
	static constexpr std::size_t kRoundOffset = 0x90;
	static constexpr std::size_t kTrackStride = 0x1c;
	static constexpr std::size_t kTrackBuffer = 0x08;
	static constexpr std::size_t kTrackCapacity = 0x0c;
	static constexpr std::size_t kTrackCount = 0x14;

	std::uint8_t* Slot(int slot) const { return io_ + kSlotOffset + kSlotStride * slot; }

	std::uint32_t Words(const std::uint8_t* at) const {
		std::uint32_t v = 0;
		std::memcpy(&v, at, sizeof(v));
		return v;
	}

	std::uint32_t State(int slot) const { return Words(Slot(slot) + kStateOffset); }
	std::uint32_t Round(int slot) const { return Words(Slot(slot) + kRoundOffset); }

	Track TrackOf(int slot, int round) const {
		const auto* p = Slot(slot) + kTrackStride * round;
		return {Words(p + kTrackBuffer), Words(p + kTrackCapacity), Words(p + kTrackCount)};
	}

	void** Table() const { return *reinterpret_cast<void***>(io_); }
	void Select(const Config& cfg) const {
		reinterpret_cast<void(__thiscall*)(void*, const Config*)>(Table()[6])(io_, &cfg);
	}

	std::uint8_t* io_;
};

} // namespace sfxt::game
