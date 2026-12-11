#include "lab/TeamWatch.hxx"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "game/battle/ActorComponents.hxx"

namespace sfxt::lab {
namespace {

constexpr std::size_t kMoveFlags = 0x94, kIndex = 0x1C30, kAssaultRole = 0x1AD0, kFacing = 0x1A90;
constexpr std::size_t kGauge = 0x30, kCap = 0x34;
constexpr std::size_t kCockpitData = 0x54, kPointCache = 0x44 + 8;

template <class T> T Read(const void* object, std::size_t offset) {
	T value;
	std::memcpy(&value, static_cast<const std::uint8_t*>(object) + offset, sizeof value);
	return value;
}

// Each side's point index in the HUD cockpit's cache; nullopt while the battle has no cockpit.
std::optional<std::array<std::uint32_t, 2>> CockpitPoints(const game::BattleSystem& s) {
	std::optional<std::array<std::uint32_t, 2>> points;
	s.ForEachObject([&](void* object) {
		if (points || !s.Is(object, s.Addresses().objects.hudCockpit)) return;
		const auto* data = Read<const std::uint8_t*>(object, kCockpitData);
		if (data) points = std::array<std::uint32_t, 2>{Read<std::uint32_t>(data, kPointCache), Read<std::uint32_t>(data, kPointCache + 8)};
	});
	return points;
}

// The fighter a side has on point: side s's fighters are 2s (its point at the start) and 2s + 1, and the low bit
// of the cockpit's point index says which of the two is in.
constexpr std::size_t PointFighter(std::size_t side, std::uint32_t point) { return 2 * side + (point & 1u); }

// visit(team index, Team::Detail::StatusComponent address) for each team, in the actor map's order.
template <class F> void ForEachTeamStatus(const game::BattleSystem& s, F&& visit) {
	const std::uintptr_t status = s.Resolved(s.Addresses().objects.teamStatus);
	if (!status) return;
	int team = 0;
	s.ForEachActor([&](void* actor) {
		if (!s.Is(actor, s.Addresses().objects.teamActor) || team >= TeamWatch::kTeams) return;
		if (const std::uintptr_t component =
		        game::actor_components::FirstOfClass(reinterpret_cast<std::uintptr_t>(actor), status))
			visit(team, component);
		++team;
	});
}

} // namespace

void TeamWatch::Begin() {
	fighters_ = {};
	points_.reset();
	counts_.clear();
	gaugeMax_ = {};
}

void TeamWatch::Live(const game::BattleSystem& s, bool fight) {
	if (const std::optional<std::array<std::uint32_t, 2>> points = CockpitPoints(s)) {
		for (std::size_t side = 0; side < 2 && points_; ++side)
			if (fight && (*points)[side] != (*points_)[side]) ++counts_["tag side " + std::to_string(side)];
		// Which fighter each side has on point, in fight frames: the tag battle's control map (EMBER_2V2.md section 1).
		for (std::size_t side = 0; side < 2 && fight; ++side)
			++counts_["point frames fighter " + std::to_string(PointFighter(side, (*points)[side]))];
		points_ = points;
	}
	s.ForEachActor([&](void* actor) {
		if (!s.Is(actor, s.Addresses().objects.charaActor)) return;
		const auto index = Read<std::uint32_t>(actor, kIndex);
		if (index >= kFighters) return;
		Fighter& f = fighters_[index];
		const auto assault = Read<std::uint32_t>(actor, kAssaultRole);
		const auto moveFlags = Read<std::uint32_t>(actor, kMoveFlags) & 0xFFFFu;
		if (f.seen && fight) {
			if (!f.assault && assault) ++counts_[assault == 2 ? "assault entry (starter)" : "assault entry (partner)"];
			for (std::uint32_t risen = moveFlags & ~f.moveFlags; risen; risen &= risen - 1) {
				char key[16];
				std::snprintf(key, sizeof key, "move 0x%x", risen & (0u - risen));
				++counts_[key];
				++counts_["moves fighter " + std::to_string(index)]; // which fighter each input slot drives
			}
		}
		f = {true, assault, moveFlags};
	});
	ForEachTeamStatus(s, [&](int team, std::uintptr_t status) {
		gaugeMax_[static_cast<std::size_t>(team)] = std::max(gaugeMax_[static_cast<std::size_t>(team)],
		                                                     Read<std::int32_t>(reinterpret_cast<const void*>(status), kGauge));
	});
}

std::map<std::string, int> TeamWatch::Counts() const {
	std::map<std::string, int> counts = counts_;
	for (int team = 0; team < kTeams; ++team)
		counts["gauge bars max team " + std::to_string(team)] = gaugeMax_[static_cast<std::size_t>(team)] / kBar;
	return counts;
}

std::array<Forward, LabBot::kMaxSlots> TeamWatch::SlotForwards(const game::BattleSystem& s, game::SidePlayers sides) {
	std::array<Forward, kFighters> facing{};
	s.ForEachActor([&](void* actor) {
		if (!s.Is(actor, s.Addresses().objects.charaActor)) return;
		const auto index = Read<std::uint32_t>(actor, kIndex);
		if (index < kFighters) facing[index] = Read<std::uint32_t>(actor, kFacing) ? Forward::Left : Forward::Right;
	});
	static_assert(kFighters == LabBot::kMaxSlots, "with two humans a side, slot k plays fighter k");
	if (sides == game::SidePlayers::Two) return facing;
	const std::optional<std::array<std::uint32_t, 2>> points = CockpitPoints(s);
	std::array<Forward, LabBot::kMaxSlots> forward{};
	for (std::size_t side = 0; side < static_cast<std::size_t>(kTeams); ++side)
		forward[side] = facing[PointFighter(side, points ? (*points)[side] : 0u)];
	return forward;
}

void TeamWatch::FillGauges(const game::BattleSystem& s) {
	ForEachTeamStatus(s, [](int, std::uintptr_t status) {
		auto* words = reinterpret_cast<std::uint8_t*>(status);
		const std::int32_t cap = Read<std::int32_t>(words, kCap);
		const std::int32_t full = cap > 0 ? std::min(cap, kFullGauge) : kFullGauge;
		std::memcpy(words + kGauge, &full, sizeof full);
	});
}

} // namespace sfxt::lab
