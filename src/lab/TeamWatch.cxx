#include "lab/TeamWatch.hxx"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "game/battle/ActorComponents.hxx"

namespace sfxt::lab {
namespace {

constexpr std::size_t kMoveFlags = 0x94, kIndex = 0x1C30, kAssaultRole = 0x1AD0, kFacing = 0x1A90;
constexpr std::size_t kGauge = 0x30, kCap = 0x34;

template <class T> T Read(const void* object, std::size_t offset) {
	T value;
	std::memcpy(&value, static_cast<const std::uint8_t*>(object) + offset, sizeof value);
	return value;
}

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

void TeamWatch::Live(const game::BattleSystem& s, const game::HudResync& hud, bool fight) {
	if (const std::optional<game::HudResync::Points> points = hud.PointIndices()) {
		const std::array<std::uint32_t, 2> before = points_ ? *points_ : points->start;
		for (std::size_t side = 0; side < 2; ++side)
			if (fight && points->now[side] != before[side]) ++counts_["tag side " + std::to_string(side)];
		points_ = points->now;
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

std::array<Forward, LabBot::kMaxSlots> TeamWatch::SlotForwards(const game::BattleSystem& s, const game::HudResync& hud, game::SidePlayers sides) {
	std::array<Forward, kFighters> facing{};
	s.ForEachActor([&](void* actor) {
		if (!s.Is(actor, s.Addresses().objects.charaActor)) return;
		const auto index = Read<std::uint32_t>(actor, kIndex);
		if (index < kFighters) facing[index] = Read<std::uint32_t>(actor, kFacing) ? Forward::Left : Forward::Right;
	});
	static_assert(kFighters == LabBot::kMaxSlots, "with two humans a side, slot k plays fighter k");
	if (sides == game::SidePlayers::Two) return facing;
	const std::optional<game::HudResync::Points> points = hud.PointIndices();
	std::array<Forward, LabBot::kMaxSlots> forward{};
	for (std::size_t side = 0; side < static_cast<std::size_t>(kTeams); ++side)
		forward[side] = facing[2 * side + (points ? points->now[side] & 1u : 0u)];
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
