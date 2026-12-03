#include "lab/LabClock.hxx"

#include <algorithm>
#include <cstdio>

namespace sfxt::lab {

LabClock::LabClock() {
	for (Series* s : {&frames_, &saves_, &loads_}) {
		s->window.reserve(8 * kWindow);
		s->battle.reserve(kMaxSamples);
	}
	for (Series& s : steps_) s.window.reserve(16 * kWindow);
}

void LabClock::Series::Add(double ms) {
	if (window.size() < window.capacity()) window.push_back(static_cast<float>(ms));
	if (battle.size() < battle.capacity()) battle.push_back(static_cast<float>(ms));
}

void LabClock::Timed(battle::BattleStep step, double ms) {
	const auto i = static_cast<std::size_t>(step);
	steps_[i].Add(ms);
	thisFrame_[i] += ms;
}

void LabClock::Save(double ms) {
	saves_.Add(ms);
}

void LabClock::Load(double ms) {
	loads_.Add(ms);
}

bool LabClock::Frame(double ms) {
	frames_.Add(ms);
	thisFrame_ = {};
	return ++windowFrames_ >= kWindow;
}

std::string LabClock::Parts() const {
	std::string out;
	for (std::size_t i = 0; i < kSteps; ++i) {
		if (thisFrame_[i] < 0.05) continue;
		char part[64];
		std::snprintf(part, sizeof part, "%s%s %.2f", out.empty() ? "" : ", ", battle::Name(static_cast<battle::BattleStep>(i)), thisFrame_[i]);
		out += part;
	}
	return out;
}

// "<name> median M p99 P max X (n)" over the samples, in ms.
std::string LabClock::Summary(const char* name, std::vector<float> samples) {
	char line[128];
	if (samples.empty()) {
		std::snprintf(line, sizeof line, "%s -", name);
		return line;
	}
	std::sort(samples.begin(), samples.end());
	const auto at = [&](double q) { return samples[std::min(samples.size() - 1, static_cast<std::size_t>(q * static_cast<double>(samples.size())))]; };
	std::snprintf(line, sizeof line, "%s median %.3f p99 %.3f max %.3f (%zu)", name, at(0.5), at(0.99), samples.back(), samples.size());
	return line;
}

std::string LabClock::WindowLine() {
	std::string line = "lab: time " + Summary("frame", frames_.window) + "; " + Summary("save", saves_.window) + "; " +
	                   Summary("load", loads_.window) + ";";
	for (std::size_t i = 0; i < kSteps; ++i) {
		std::vector<float>& w = steps_[i].window;
		if (w.empty()) continue;
		std::sort(w.begin(), w.end());
		char part[64];
		std::snprintf(part, sizeof part, " %s %.3f", battle::Name(static_cast<battle::BattleStep>(i)), w[w.size() / 2]);
		line += part;
	}
	for (Series* s : {&frames_, &saves_, &loads_}) s->window.clear();
	for (Series& s : steps_) s.window.clear();
	windowFrames_ = 0;
	return line;
}

std::string LabClock::BattleLine() const {
	return "lab: battle time " + Summary("frame", frames_.battle) + "; " + Summary("save", saves_.battle) + "; " +
	       Summary("load", loads_.battle);
}

void LabClock::Reset() {
	for (Series* s : {&frames_, &saves_, &loads_}) s->window.clear(), s->battle.clear();
	for (Series& s : steps_) s.window.clear();
	thisFrame_ = {};
	windowFrames_ = 0;
}

} // namespace sfxt::lab
