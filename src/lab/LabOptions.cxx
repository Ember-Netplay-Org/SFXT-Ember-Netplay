#include "lab/LabOptions.hxx"

#include <algorithm>
#include <charconv>
#include <iterator>
#include <string_view>

namespace sfxt::lab {
namespace {

// The comma-separated fields of a switch.
std::vector<std::string_view> Fields(std::string_view value) {
	std::vector<std::string_view> fields;
	while (!value.empty()) {
		const std::size_t comma = value.find(',');
		fields.push_back(value.substr(0, comma));
		if (comma == std::string_view::npos) break;
		value.remove_prefix(comma + 1);
	}
	return fields;
}

template <class T> bool Number(std::string_view text, T& out, int base = 10) {
	if (base == 16 && (text.starts_with("0x") || text.starts_with("0X"))) text.remove_prefix(2);
	const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), out, base);
	return error == std::errc() && end == text.data() + text.size();
}

bool On(const Environment& env, const char* name) {
	const char* value = env(name);
	return value && *value && std::string_view(value) != "0";
}

bool Fail(std::string* why, std::string reason) {
	if (why) *why = std::move(reason);
	return false;
}

bool ReadSyncTest(std::string_view value, LabOptions& o, std::string* why) {
	const std::vector<std::string_view> f = Fields(value);
	if (f.empty() || !Number(f[0], o.distance) || o.distance < 0 || o.distance > 8)
		return Fail(why, "SFXT_SYNCTEST: the depth is 0 (reference) or 1..8");
	for (std::size_t i = 1; i < f.size(); ++i) {
		if (f[i] == "mispredict") o.mispredict = true;
		else if (f[i] == "everyframe") o.inputsIgnoredToo = true;
		else if (!Number(f[i], o.scheduleSeed)) return Fail(why, "SFXT_SYNCTEST: a schedule seed (a number), mispredict or everyframe");
	}
	if (o.mispredict && o.distance == 0) return Fail(why, "SFXT_SYNCTEST: mispredict needs a depth");
	return true;
}

bool ReadBot(std::string_view value, LabOptions& o, std::string* why) {
	const std::vector<std::string_view> f = Fields(value);
	const std::optional<BotProfile> profile = f.empty() ? std::nullopt : ParseBotProfile(f[0]);
	if (!profile)
		return Fail(why, "SFXT_LAB_BOT: standard, fireballs, supers, crossarts, pandora, assault, tags, throws, corner, idle, taunt or mirror");
	o.bot = *profile;
	if (f.size() > 1 && !Number(f[1], o.botSeed)) return Fail(why, "SFXT_LAB_BOT: the seed is a number");
	return true;
}

bool ReadDiscover(std::string_view value, LabOptions& o, std::string* why) {
	for (const std::string_view field : Fields(value)) {
		int frame = 0;
		if (!Number(field, frame) || frame < 0) return Fail(why, "SFXT_LAB_DISCOVER: fight frames, comma-separated");
		o.discoverAt.push_back(frame);
	}
	std::sort(o.discoverAt.begin(), o.discoverAt.end());
	return true;
}

// Frame ranges `<a>-<b>` (or one frame), comma-separated.
bool ReadRanges(const char* name, std::string_view value, std::vector<std::pair<int, int>>& out, std::string* why) {
	for (const std::string_view field : Fields(value)) {
		const std::size_t dash = field.find('-');
		const std::string_view head = field.substr(0, dash);
		const std::string_view tail = dash == std::string_view::npos ? head : field.substr(dash + 1);
		int first = 0, last = 0;
		if (!Number(head, first) || !Number(tail, last) || last < first)
			return Fail(why, std::string(name) + ": frame ranges <a>-<b>, comma-separated");
		out.emplace_back(first, last);
	}
	return true;
}

// SFXT_LAB_FRAMES and SFXT_LAB_FRAME_DUMPS (the frame record's), for the lab and for a room's match.
bool ReadFrameRecordSwitches(const Environment& env, int& detail, std::vector<std::pair<int, int>>& dumps, std::string* why) {
	if (const char* frames = env("SFXT_LAB_FRAMES"); frames && *frames) {
		if (!Number(std::string_view(frames), detail) || detail < 0 || detail > 2)
			return Fail(why, "SFXT_LAB_FRAMES: 0, 1 (hashes per part) or 2 (and per entry)");
	}
	if (const char* ranges = env("SFXT_LAB_FRAME_DUMPS"); ranges && !ReadRanges("SFXT_LAB_FRAME_DUMPS", ranges, dumps, why)) return false;
	if (!dumps.empty() && !detail) return Fail(why, "SFXT_LAB_FRAME_DUMPS: needs SFXT_LAB_FRAMES");
	return true;
}

} // namespace

bool LabOptions::Shoots(int frame) const {
	return std::any_of(shots.begin(), shots.end(), [&](const auto& r) { return frame >= r.first && frame <= r.second; });
}

bool SyncTestRequested(const Environment& env) {
	return env("SFXT_SYNCTEST") != nullptr;
}

std::optional<LabOptions> ReadLabOptions(const Environment& env, std::string* why) {
	LabOptions o;
	const char* synctest = env("SFXT_SYNCTEST");
	if (!synctest) {
		Fail(why, "SFXT_SYNCTEST is not set");
		return std::nullopt;
	}
	if (!ReadSyncTest(synctest, o, why)) return std::nullopt;
	if (const char* bot = env("SFXT_LAB_BOT"); bot && !ReadBot(bot, o, why)) return std::nullopt;
	if (const char* seed = env("SFXT_LAB_SEED"); seed && !Number(std::string_view(seed), o.battleSeed, 16)) {
		Fail(why, "SFXT_LAB_SEED: a hex number");
		return std::nullopt;
	}
	if (const char* discover = env("SFXT_LAB_DISCOVER"); discover && !ReadDiscover(discover, o, why)) return std::nullopt;
	if (const char* shots = env("SFXT_LAB_SHOTS"); shots && !ReadRanges("SFXT_LAB_SHOTS", shots, o.shots, why)) return std::nullopt;
	if (const char* trace = env("SFXT_LAB_TRACE"); trace && !ReadRanges("SFXT_LAB_TRACE", trace, o.trace, why)) return std::nullopt;
	if (const char* hitch = env("SFXT_LAB_HITCH_MS")) {
		int ms = 0;
		if (!Number(std::string_view(hitch), ms) || ms <= 0) {
			Fail(why, "SFXT_LAB_HITCH_MS: a whole number of ms above 0");
			return std::nullopt;
		}
		o.hitchMs = ms;
	}
	if (const char* stream = env("SFXT_LAB_STREAM"); stream && *stream) {
		const std::vector<std::string_view> f = Fields(stream);
		LabOptions::Stream s;
		if (f.size() != 2 || !Number(f[0], s.frame) || !Number(f[1], s.count) || s.frame < 0 || s.count <= 0) {
			Fail(why, "SFXT_LAB_STREAM: <battle frame>,<frames>");
			return std::nullopt;
		}
		o.stream = s;
	}
	if (const char* skip = env("SFXT_LAB_INTRO_SKIP"); skip && *skip) {
		const std::string_view side(skip);
		if (side == "both") o.introSkip = {true, true};
		else if (side == "p1") o.introSkip = {true, false};
		else if (side == "p2") o.introSkip = {false, true};
		else {
			Fail(why, "SFXT_LAB_INTRO_SKIP: both, p1 or p2");
			return std::nullopt;
		}
	}
	if (const char* slots = env("SFXT_LAB_SLOTS"); slots && *slots) {
		int mask = 0;
		if (!Number(std::string_view(slots), mask) || mask <= 0 || mask > 15) {
			Fail(why, "SFXT_LAB_SLOTS: the bot's input slots as a mask, 1 to 15 (1 slot 0, 2 slot 1, 4 slot 2, 8 slot 3)");
			return std::nullopt;
		}
		o.botSlots = static_cast<std::uint8_t>(mask);
	}
	if (const char* gauge = env("SFXT_LAB_GAUGE"); gauge && *gauge) {
		if (std::string_view(gauge) != "full") {
			Fail(why, "SFXT_LAB_GAUGE: full");
			return std::nullopt;
		}
		o.gaugeFull = true;
	}
	o.x1 = On(env, "SFXT_LAB_X1");
	o.keepBytes = On(env, "SFXT_LAB_BYTES");
	o.vfxLines = On(env, "SFXT_LAB_VFX");
	if (const char* crash = env("SFXT_LAB_CRASH"); crash && (!Number(std::string_view(crash), o.crashAt) || o.crashAt < 0)) {
		Fail(why, "SFXT_LAB_CRASH: a battle frame");
		return std::nullopt;
	}
	std::string devWhy;
	o.dev = ReadDevSwitches(env, &devWhy);
	if (!devWhy.empty()) {
		Fail(why, devWhy);
		return std::nullopt;
	}
	return o;
}

DevSwitches ReadDevSwitches(const Environment& env, std::string* why) {
	DevSwitches d;
	std::string problems;
	const auto note = [&](const std::string& reason) { problems += (problems.empty() ? "" : "; ") + reason; };
	if (const char* bot = env("SFXT_NETPLAY_BOT"); bot && *bot) {
		const std::vector<std::string_view> f = Fields(bot);
		BotChoice choice;
		const std::optional<BotProfile> profile = ParseBotProfile(f[0]);
		const bool hex = f.size() > 1 && (f[1].starts_with("0x") || f[1].starts_with("0X"));
		if (!profile || (f.size() > 1 && !Number(f[1], choice.seed, hex ? 16 : 10))) {
			note("SFXT_NETPLAY_BOT: <profile>[,<seed>], a profile LabBot knows");
		} else {
			choice.profile = *profile;
			d.netplayBot = choice;
		}
	}
	std::string reason;
	if (!ReadFrameRecordSwitches(env, d.frameRecord, d.frameDumps, &reason)) {
		d.frameRecord = 0;
		d.frameDumps.clear();
		note(reason);
	}
	if (const char* probe = env("SFXT_PRESENT_PROBE"); probe && *probe) {
		if (!Number(std::string_view(probe), d.presentProbe) || d.presentProbe < 0 || d.presentProbe > 2) {
			d.presentProbe = 0;
			note("SFXT_PRESENT_PROBE: 0, 1 or 2");
		}
	}
	d.soundLines = On(env, "SFXT_LAB_SOUND");
	if (const char* fault = env("SFXT_DEV_FAULT"); fault && *fault) {
		static constexpr std::pair<std::string_view, DevFault> kKinds[] = {
			{"av", DevFault::Av},           {"thread", DevFault::Thread},     {"heap", DevFault::Heap},
			{"stack", DevFault::Stack},     {"abort", DevFault::Abort},       {"terminate", DevFault::Terminate},
			{"purecall", DevFault::PureCall}, {"parameter", DevFault::Parameter}, {"hang", DevFault::Hang}};
		const std::vector<std::string_view> f = Fields(fault);
		const auto kind = std::find_if(std::begin(kKinds), std::end(kKinds), [&](const auto& k) { return k.first == f[0]; });
		DevFaultPlan plan;
		if (kind == std::end(kKinds) || (f.size() > 1 && (!Number(f[1], plan.seconds) || plan.seconds < 0))) {
			note("SFXT_DEV_FAULT: <kind>[,<seconds>] (av, thread, heap, stack, abort, terminate, purecall, parameter, hang)");
		} else {
			plan.fault = kind->second;
			d.fault = plan;
		}
	}
	if (const char* desync = env("SFXT_DEV_DESYNC"); desync && *desync) {
		const std::string_view value(desync);
		const std::size_t colon = value.find(':');
		if (colon != std::string_view::npos) d.desyncPart = std::string(value.substr(colon + 1));
		if (!Number(value.substr(0, colon), d.desyncFrom) || d.desyncFrom < 0 || (colon != std::string_view::npos && d.desyncPart.empty())) {
			d.desyncFrom = -1;
			d.desyncPart.clear();
			note("SFXT_DEV_DESYNC: a GGPO frame, from 0, and after a colon the name of one part of the hash");
		}
	}
	if (why) *why = problems;
	return d;
}

} // namespace sfxt::lab
