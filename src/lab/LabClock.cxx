#include "lab/LabClock.hxx"

#include <algorithm>
#include <cstdio>

namespace sfxt::lab {

// A window holds kWindow frames: one frame sample each, up to 8 saves and loads each (a depth-8 check), and each step
// up to 16 times. Only frames, saves and loads are kept for the battle's line.
LabClock::LabClock() {
	for (Series* s : {&frames_, &framesNoHash_}) s->Limit(kWindow, kMaxSamples);
	for (Series* s : {&saves_, &loads_}) s->Limit(8 * kWindow, kMaxSamples);
	for (Series& s : steps_) s.Limit(16 * kWindow, 0);
}

void LabClock::Series::Limit(std::size_t windowLimit, std::size_t battleLimit) {
	windowMax = windowLimit;
	battleMax = battleLimit;
	window.reserve(windowMax);
	battle.reserve(battleMax);
}

void LabClock::Series::Add(double ms) {
	if (window.size() < windowMax) window.push_back(static_cast<float>(ms));
	if (battle.size() < battleMax) battle.push_back(static_cast<float>(ms));
}

void LabClock::Series::Clear() {
	window.clear();
	battle.clear();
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
	framesNoHash_.Add(ms - thisFrame_[static_cast<std::size_t>(battle::BattleStep::Hash)]);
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
		char part[80];
		const std::size_t p99 = std::min(w.size() - 1, w.size() * 99 / 100);
		std::snprintf(part, sizeof part, " %s %.3f/%.3f/%.3f", battle::Name(static_cast<battle::BattleStep>(i)), w[w.size() / 2], w[p99],
		              w.back());
		line += part;
	}
	for (Series* s : {&frames_, &framesNoHash_, &saves_, &loads_}) s->window.clear();
	for (Series& s : steps_) s.window.clear();
	windowFrames_ = 0;
	return line;
}

std::string LabClock::BattleLine() const {
	return "lab: battle time " + Summary("frame", frames_.battle) + "; " + Summary("save", saves_.battle) + "; " +
	       Summary("load", loads_.battle) + "; " + Summary("frame without the lab's hashes", framesNoHash_.battle);
}

void LabClock::Reset() {
	for (Series* s : {&frames_, &framesNoHash_, &saves_, &loads_}) s->Clear();
	for (Series& s : steps_) s.Clear();
	thisFrame_ = {};
	windowFrames_ = 0;
}

} // namespace sfxt::lab
