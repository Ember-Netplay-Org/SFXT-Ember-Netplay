#pragma once

// lab/ViewDump (SFXT_PRESENT_PROBE=2, for lab/PresentProbe): the view director (the camera) at every present, kept in
// memory until the battle ends (no disk write on the present path), then written to <folder>/view-<battle>.bin for
// tools/view-diff.py. One record per present: {shown frame, present, memento bytes m, object bytes o} as four 32-bit
// words, then the director's memento as the shown frame's save recorded it and the object's first o (<= 0x800)
// readable bytes. Game thread only.

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "game/battle/BattleObjects.hxx"
#include "lab/Readable.hxx"

namespace sfxt::lab {

class ViewDump {
public:
	explicit ViewDump(std::filesystem::path folder) : folder_(std::move(folder)) {}

	bool On() const { return !folder_.empty(); }
	void Begin(unsigned battle) {
		battle_ = battle;
		records_.clear();
	}
	// The newest save's camera memento (the frame held, shown at the next present).
	void Held(const std::vector<std::uint8_t>& cameraMemento) { heldCamera_ = cameraMemento; }

	void Present(const game::BattleSystem& s, std::uint32_t present, int shown) {
		const void* view = s.Find(s.Addresses().objects.viewDirector);
		const std::uint32_t size = view ? static_cast<std::uint32_t>(Readable(view, kViewBytes)) : 0;
		const std::uint32_t header[4] = {static_cast<std::uint32_t>(shown), present, static_cast<std::uint32_t>(heldCamera_.size()), size};
		const auto* bytes = reinterpret_cast<const std::uint8_t*>(header);
		records_.insert(records_.end(), bytes, bytes + sizeof header);
		records_.insert(records_.end(), heldCamera_.begin(), heldCamera_.end());
		if (size) records_.insert(records_.end(), static_cast<const std::uint8_t*>(view), static_cast<const std::uint8_t*>(view) + size);
	}

	void End() {
		if (records_.empty()) return;
		std::ofstream out(folder_ / ("view-" + std::to_string(battle_) + ".bin"), std::ios::binary);
		out.write(reinterpret_cast<const char*>(records_.data()), static_cast<std::streamsize>(records_.size()));
		records_.clear();
	}

private:
	static constexpr std::size_t kViewBytes = 0x800;

	std::filesystem::path folder_; // empty: no dump
	unsigned battle_ = 0;
	std::vector<std::uint8_t> heldCamera_;
	std::vector<std::uint8_t> records_;
};

} // namespace sfxt::lab
