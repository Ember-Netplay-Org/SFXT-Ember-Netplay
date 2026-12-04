// What a frame showed, and a replay's correction of it (PresentLook.hxx).
#include "lab/PresentLook.hxx"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <span>

#include "game/battle/BattleObjects.hxx"

namespace sfxt::lab {

namespace {

constexpr std::size_t kActorPosition = 0x60;                 // XG::SFTK::Actor's position, x y z (FRaccie's projectile log)
constexpr std::size_t kPoseBegin = 0x130, kPoseEnd = 0x1A30; // the fighter memento's pose (HashMasks' kFighterPose)
constexpr float kPlainFloat = 1.0e6f;                        // larger magnitudes are pointers or flags read as floats

const char* PartName(std::size_t part) {
	static const char* const names[kLookParts] = {"fighter #0", "fighter #1", "fighter #2", "fighter #3", "camera", "timer"};
	return names[part];
}

// How one memento changed between two looks: the words that differ outside [maskBegin, maskEnd), the largest change of
// a plain float among them and where; the largest plain-float change inside the mask.
struct MementoChange {
	std::size_t words = 0, at = 0;
	float largest = 0, maskedLargest = 0;
};

MementoChange Diff(std::span<const std::uint8_t> a, std::span<const std::uint8_t> b, std::size_t maskBegin, std::size_t maskEnd) {
	MementoChange c;
	const std::size_t n = std::min(a.size(), b.size()) / 4 * 4;
	for (std::size_t at = 0; at < n; at += 4) {
		if (std::memcmp(&a[at], &b[at], 4) == 0) continue;
		float x, y;
		std::memcpy(&x, &a[at], 4);
		std::memcpy(&y, &b[at], 4);
		const bool plain = std::isfinite(x) && std::isfinite(y) && std::fabs(x) < kPlainFloat && std::fabs(y) < kPlainFloat;
		const float d = plain ? std::fabs(x - y) : 0.0f;
		if (at >= maskBegin && at < maskEnd) {
			c.maskedLargest = std::max(c.maskedLargest, d);
			continue;
		}
		if (c.words++ == 0 || d > c.largest) c.at = at;
		c.largest = std::max(c.largest, d);
	}
	return c;
}

void Append(std::string& out, const char* format, ...) {
	char text[256];
	va_list args;
	va_start(args, format);
	std::vsnprintf(text, sizeof text, format, args);
	va_end(args);
	out += text;
}

} // namespace

void ReadLook(const game::BattleSystem& s, game::FrameKey key, int frame, std::uint32_t evaLive, Look& look) {
	look.frame = frame;
	look.clock = s.SpawnClock();
	look.evaLive = evaLive;
	for (PartLook& part : look.parts) part.seen = false;
	std::size_t fighter = kFighter0;
	const game::BattleAddresses& a = s.Addresses();
	game::ForEachRecorded(s, key, [&](const game::RecordedEntry& e) {
		if (e.status != game::Recorded::Entry) return;
		std::size_t part = kLookParts;
		if (s.Is(e.object, a.objects.charaActor)) {
			if (fighter > kFighter3) return;
			part = fighter++;
		} else if (s.Is(e.object, a.objects.viewDirector)) part = kCamera;
		else if (s.Is(e.object, a.objects.timeDirector)) part = kTimer;
		else return;
		PartLook& p = look.parts[part];
		p.seen = true;
		p.memento.assign(e.memento.begin(), e.memento.end());
		std::memcpy(p.position.data(), static_cast<const std::uint8_t*>(e.object) + kActorPosition, sizeof p.position);
	});
}

std::string CorrectionTally::Compare(const Look& was, const Look& now) {
	Counts& c = counts_;
	++c.compared;
	std::string out;
	bool moved = false, posed = false;
	for (std::size_t part = 0; part < kLookParts; ++part) {
		const PartLook& a = was.parts[part];
		const PartLook& b = now.parts[part];
		if (!a.seen || !b.seen) continue;
		const bool fighter = part <= kFighter3;
		const MementoChange m = Diff(a.memento, b.memento, fighter ? kPoseBegin : 0, fighter ? kPoseEnd : 0);
		float shift = 0;
		if (fighter)
			for (std::size_t i = 0; i < 2; ++i) shift = std::max(shift, std::fabs(a.position[i] - b.position[i]));
		if (!m.words && m.maskedLargest == 0 && shift == 0) continue;
		Append(out, " %s", PartName(part));
		if (fighter) {
			Append(out, " moved %.3f (x %.2f->%.2f y %.2f->%.2f)", shift, a.position[0], b.position[0], a.position[1], b.position[1]);
			Append(out, " pose %.3f", m.maskedLargest);
			moved |= shift > 0;
			posed |= m.maskedLargest > 0;
			c.fighterLargest = std::max(c.fighterLargest, shift);
			c.poseLargest = std::max(c.poseLargest, m.maskedLargest);
		}
		Append(out, " %zu words (largest %.3f at +0x%zX);", m.words, m.largest, m.at);
		if (part == kCamera && m.words) ++c.cameraChanged, c.cameraLargest = std::max(c.cameraLargest, m.largest);
		if (part == kTimer && m.words) ++c.timerChanged;
	}
	c.fighterMoved += moved;
	c.poseChanged += posed;
	if (was.evaLive != now.evaLive) {
		++c.evaDiffers;
		(now.evaLive > was.evaLive ? c.evaMore : c.evaFewer) += 1;
	}
	Append(out, " live effects %u->%u", was.evaLive, now.evaLive);
	return out;
}

void CorrectionTally::LogBattle(const netplay::LogSink& log, int orphansMost) const {
	const Counts& c = counts_;
	netplay::Logf(log,
	              "present: corrections: %u compared; fighters moved in %u (largest %.3f), poses changed in %u (largest %.3f), camera changed "
	              "in %u (largest %.3f), timer in %u; live effects differ in %u (more after the replay %u, fewer %u), orphans at most %d",
	              c.compared, c.fighterMoved, c.fighterLargest, c.poseChanged, c.poseLargest, c.cameraChanged, c.cameraLargest, c.timerChanged,
	              c.evaDiffers, c.evaMore, c.evaFewer, orphansMost);
}

} // namespace sfxt::lab
