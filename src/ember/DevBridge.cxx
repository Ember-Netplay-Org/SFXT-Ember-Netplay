// A lab build's stand-in for SFxT's bridge (DevBridge.hxx).
#include "ember/DevBridge.hxx"

#include "sfxt/Sfxt.hxx"

#include "common/SkillBadge.hxx"
#include "ui/ShellView.hxx"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <optional>
#include <sstream>
#include <string>

namespace sfxte {

namespace {

// What the switches ask, read once.
struct StandIn {
	std::map<std::string, sf4e::SkillBadge> classes; // by player name
	std::optional<sf4e::SkillBadge> own;             // this copy's (SFXT_NAME) class
	std::optional<std::pair<std::uint64_t, std::uint64_t>> points; // fighter, account
};

// "<band>": a settled class 1 to 10, or 0 for placing.
std::optional<sf4e::SkillBadge> BadgeOf(const std::string& text)
{
	char* end = nullptr;
	const unsigned long band = std::strtoul(text.c_str(), &end, 10);
	if (text.empty() || *end || band > sf4e::SkillBadge::Classes) return std::nullopt;
	return band ? sf4e::SkillBadge::OfClass(static_cast<std::uint8_t>(band), true) : sf4e::SkillBadge::Placing();
}

StandIn s_standIn;

} // namespace

bool UseDevBridge(const std::string& ownName)
{
	StandIn standIn;
	if (const char* classes = std::getenv("SFXT_DEV_CLASSES"); classes && *classes) {
		std::istringstream list(classes);
		for (std::string item; std::getline(list, item, ',');) {
			const std::size_t colon = item.rfind(':');
			const std::optional<sf4e::SkillBadge> badge = colon == std::string::npos ? std::nullopt : BadgeOf(item.substr(colon + 1));
			if (!badge || colon == 0) {
				sfxt::Log("dev bridge: SFXT_DEV_CLASSES item \"%s\" is not <name>:<band 0-10>: left out", item.c_str());
				continue;
			}
			const std::string name = item.substr(0, colon);
			standIn.classes[name] = *badge;
			if (name == ownName) standIn.own = *badge;
		}
		sfxt::Log("dev bridge: classes for %zu player(s)%s", standIn.classes.size(), standIn.own ? ", this copy's own included" : "");
	}
	if (const char* points = std::getenv("SFXT_DEV_POINTS"); points && *points) {
		unsigned long long fighter = 0, account = 0;
		if (std::sscanf(points, "%llu,%llu", &fighter, &account) == 2) standIn.points.emplace(fighter, account);
		else sfxt::Log("dev bridge: SFXT_DEV_POINTS=%s is not <fighter points>,<account points>: none", points);
	}
	s_standIn = std::move(standIn);
	return !s_standIn.classes.empty() || s_standIn.points;
}

void FillDevBridge(sf4e::ui::ShellView& view)
{
	const StandIn& standIn = s_standIn;
	for (auto& member : view.room.members)
		if (const auto found = standIn.classes.find(member.name); found != standIn.classes.end()) member.badge = found->second;
	if (standIn.own) {
		auto& standing = view.rankings.standing;
		standing.loaded = true;
		standing.value.kind = sf4e::netplay::rankings::Standing::Kind::Ranked;
		standing.value.classesShown = true;
		standing.value.badge = *standIn.own;
	}
	if (standIn.points) {
		auto& levels = view.levels;
		levels.loaded = true;
		levels.value.kind = sf4e::netplay::levels::Own::Kind::Counted;
		levels.value.account.points = standIn.points->second;
		for (auto& fighter : levels.value.fighters) fighter.points = standIn.points->first;
	}
}

} // namespace sfxte
