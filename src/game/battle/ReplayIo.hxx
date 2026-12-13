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
	explicit ReplayIo(std::uint8_t* io) : io_(io) {}
	static constexpr unsigned kCapacity = 30720 / 3;
	static constexpr int kSlots = 4, kRounds = 5;
	static constexpr unsigned kAllSlots = (1u << kSlots) - 1;

	// The native director advances all four slots together for Watch.
	static unsigned Cursor(const void* director) {
		return Words(static_cast<const std::uint8_t*>(director) + 0x58);
	}

	bool Idle() const {
		if (io_ == nullptr) return true;
		for (int slot = 0; slot < kSlots; ++slot)
			if (State(slot) != 0) return false;
		return true;
	}

	// Only when every slot plays the same round (<5). Else -1.
	int PlayingRound() const {
		if (io_ == nullptr) return -1;
		int round = -1;
		for (int slot = 0; slot < kSlots; ++slot) {
			if (State(slot) != 2) return -1;
			const std::uint32_t r = Round(slot);
			if (r >= kRounds) return -1;
			if (round < 0) round = static_cast<int>(r);
			else if (static_cast<int>(r) != round) return -1;
		}
		return round;
	}

	// Preflight the entire load before changing any track. Stop flushes the last
	// repeat. The game must accept every sample before playback is published.
	template <class Source> bool LoadAndPlay(int round, unsigned frames, Source padAt) {
		if (!io_ || round < 0 || round >= kRounds || !frames || frames > kCapacity) return false;
		for (int slot = 0; slot < kSlots; ++slot) {
			const Track track = TrackOf(slot, round);
			if (!track.buffer || track.capacity < 3u * frames) return false;
		}
		Select({0, kAllSlots, static_cast<unsigned>(round)});
		for (int slot = 0; slot < kSlots; ++slot) {
			if (State(slot) != 1) { Stop(); return false; }
		}
		using Write = void(__thiscall*)(void*, int, std::uint32_t);
		const auto append = reinterpret_cast<Write>(Table()[8]);
		for (unsigned frame = 0; frame < frames; ++frame) {
			const auto pads = padAt(frame);
			for (int slot = 0; slot < kSlots; ++slot) append(io_, slot, pads[static_cast<std::size_t>(slot)]);
		}
		Stop();
		for (int slot = 0; slot < kSlots; ++slot)
			if (TrackOf(slot, round).count != frames) return false;
		return Resume(round);
	}

	bool Resume(int round) {
		if (!io_ || round < 0 || round >= kRounds) return false;
		Select({1, kAllSlots, static_cast<unsigned>(round)});
		if (PlayingRound() == round) return true;
		Stop();
		return false;
	}

	void Stop() {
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

	static std::uint32_t Words(const std::uint8_t* at) {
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
	void Select(const Config& cfg) {
		reinterpret_cast<void(__thiscall*)(void*, const Config*)>(Table()[6])(io_, &cfg);
	}

	std::uint8_t* io_;
};

} // namespace sfxt::game
