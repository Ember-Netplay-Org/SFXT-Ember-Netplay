// The impairment model (BUILD_PLAN §2 I7, frozen): which datagrams a link drops and when each datagram or stream
// chunk is due. The C++ proxy of the GGPO mesh test uses this header; the Rust bridge has the same model in
// rust/sfxt-bridge/src/impair.rs, and tests/data/impair-golden.json holds the decisions both must reproduce bit for bit,
// so an in-process GGPO run and an e2e bridge run with the same config and seed see the same network.
//
// Header-only, no Windows or GGPO includes. Not thread-safe: the caller owns one Impairer per origin and serialises
// calls to it (the proxy's single pump thread; a Mutex in the bridge).
//
// Where I7 leaves a choice open, this model fixes it the same way in both implementations:
// - Rule choice. For a packet to seat `dst` of class `c`, the rule that names the seat beats `*`, and among those a
//   named class beats `class=all` (score 2 for the seat, 1 for the class); on a tie the later rule wins. Rules do
//   not merge: the chosen rule's values are the whole impairment. No rule matches: pass-through (due = now).
// - The packet number n counts every datagram offered on the link, from 0, whatever its class, armed or not, with or
//   without a matching rule, so it depends only on what the link carried.
// - Arming gates drops only (I7: "drop if armed"); delay and jitter apply from the first packet. An outage's
//   `at_ms` counts from the moment the link was armed. Arm() on an armed link keeps the first time.
// - Streams (the game's TCP) take their jitter draw from their own per-link chunk counter m, with the link id L + 64
//   in place of L, so a stream's draws are independent of the datagrams' on the same link. Loss, drop_every and
//   outages never touch streams (I7: "streams: never dropped").
// - Loss is parsed as a percent with up to 4 decimals and kept as an integer in millionths, so the parse needs no
//   floating point and both languages get the same probability, `lossMillionths / 1e6`.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sfxt::impair {

// A link id is src * 8 + dst (I7); seats are 0..5 (I1, D9), so 8 per row leaves room and keeps L < 64.
constexpr int kMaxSeats = 6;
constexpr int kLinkStride = 8;
constexpr int kLinks = kLinkStride * kLinkStride;
// Stream draws use link id L + kStreamLinkOffset (see the header comment); every L is below it.
constexpr uint64_t kStreamLinkOffset = kLinks;

// Parser limits: large enough for any test (the matrix tops out at 250 ms one way, 30 ms jitter), small enough that
// due = now + delay + jitter never overflows and a typo like delay=50000000 is refused instead of hanging a run.
constexpr uint32_t kMaxDelayMs = 60000;
constexpr uint32_t kMaxDropEvery = 1000000;
constexpr uint64_t kMaxOutageMs = 24ull * 60 * 60 * 1000;
constexpr uint32_t kLossScale = 1000000;            // millionths: percent with 4 decimals
constexpr uint32_t kLossDecimals = 4;

// What a datagram carries (the I3 datagram kinds 1, 2, 3). TCP is a stream and has its own call.
enum class DatagramClass : uint8_t { Vdp, Udp, Ggpo };
// What a rule applies to.
enum class ClassFilter : uint8_t { All, Vdp, Udp, Ggpo, Tcp };
// Bridge: arm a link at its first GGPO datagram. GGPO test: the proxy arms every link at synchronisation.
enum class Arming : uint8_t { Manual, FirstGgpo };

constexpr int kAnySeat = -1;

struct Outage {
	uint64_t atMs = 0;
	uint64_t lenMs = 0;
};

struct Rule {
	int target = kAnySeat;   // a destination seat 0..5, or kAnySeat for '*'
	ClassFilter classes = ClassFilter::All;
	uint32_t delayMs = 0;
	uint32_t jitterMs = 0;
	uint32_t lossMillionths = 0;
	uint32_t dropEvery = 0;   // 0 = off
	std::vector<Outage> outages;

	double Loss() const { return static_cast<double>(lossMillionths) / kLossScale; }
};

struct Config {
	std::vector<Rule> rules;
};

struct Decision {
	bool drop = false;
	uint64_t dueMs = 0;   // computed for a dropped datagram too, so both implementations can be compared on it
};

// One reliable stream's release clock: chunks leave in order, never before the previous one.
struct StreamClock {
	uint64_t prevDueMs = 0;
};

// The splitmix64 finaliser as a hash of x (Steele, Lea, Flood 2014), as I7 names it.
constexpr uint64_t SplitMix64(uint64_t x) {
	uint64_t z = x + 0x9E3779B97F4A7C15ull;
	z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
	z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
	return z ^ (z >> 31);
}

// The top 53 bits as a double in [0, 1): exact, so the same in every language.
inline double Unit(uint64_t r) { return static_cast<double>(r >> 11) * 0x1.0p-53; }

namespace detail {

inline std::string_view Trim(std::string_view s) {
	while (!s.empty() && s.front() == ' ') s.remove_prefix(1);
	while (!s.empty() && s.back() == ' ') s.remove_suffix(1);
	return s;
}

// Splits on sep, keeping empty pieces (so "a;;b" and "a;" are refused by the empty piece).
inline std::vector<std::string_view> Split(std::string_view s, char sep) {
	std::vector<std::string_view> parts;
	size_t start = 0;
	for (;;) {
		size_t at = s.find(sep, start);
		parts.push_back(s.substr(start, at == std::string_view::npos ? std::string_view::npos : at - start));
		if (at == std::string_view::npos) return parts;
		start = at + 1;
	}
}

// Plain decimal digits, no sign, at most 10 of them (so the value fits u64 before the limit check).
inline std::optional<uint64_t> Unsigned(std::string_view s, uint64_t max) {
	if (s.empty() || s.size() > 10) return std::nullopt;
	uint64_t v = 0;
	for (char c : s) {
		if (c < '0' || c > '9') return std::nullopt;
		v = v * 10 + static_cast<uint64_t>(c - '0');
	}
	if (v > max) return std::nullopt;
	return v;
}

// A percent 0..100 with up to 4 decimals ("3", "0.5", "12.25"), in millionths.
inline std::optional<uint32_t> LossMillionths(std::string_view s) {
	size_t dot = s.find('.');
	std::string_view whole = s.substr(0, dot);
	std::optional<uint64_t> w = Unsigned(whole, 100);
	if (!w) return std::nullopt;
	uint64_t frac = 0;
	if (dot != std::string_view::npos) {
		std::string_view digits = s.substr(dot + 1);
		if (digits.empty() || digits.size() > kLossDecimals) return std::nullopt;
		std::optional<uint64_t> f = Unsigned(digits, 9999);
		if (!f) return std::nullopt;
		frac = *f;
		for (size_t i = digits.size(); i < kLossDecimals; ++i) frac *= 10;
	}
	uint64_t millionths = *w * 10000 + frac;
	if (millionths > kLossScale) return std::nullopt;
	return static_cast<uint32_t>(millionths);
}

inline std::optional<ClassFilter> ClassByName(std::string_view s) {
	if (s == "all") return ClassFilter::All;
	if (s == "vdp") return ClassFilter::Vdp;
	if (s == "udp") return ClassFilter::Udp;
	if (s == "ggpo") return ClassFilter::Ggpo;
	if (s == "tcp") return ClassFilter::Tcp;
	return std::nullopt;
}

inline const char* ClassName(ClassFilter c) {
	switch (c) {
	case ClassFilter::All: return "all";
	case ClassFilter::Vdp: return "vdp";
	case ClassFilter::Udp: return "udp";
	case ClassFilter::Ggpo: return "ggpo";
	case ClassFilter::Tcp: return "tcp";
	}
	return "all";
}

inline ClassFilter FilterOf(DatagramClass c) {
	switch (c) {
	case DatagramClass::Vdp: return ClassFilter::Vdp;
	case DatagramClass::Udp: return ClassFilter::Udp;
	case DatagramClass::Ggpo: return ClassFilter::Ggpo;
	}
	return ClassFilter::Vdp;
}

enum class Key : uint8_t { Class, Delay, Jitter, Loss, DropEvery, Outage };
constexpr size_t kKeys = 6;

inline std::optional<Key> KeyByName(std::string_view s) {
	if (s == "class") return Key::Class;
	if (s == "delay") return Key::Delay;
	if (s == "jitter") return Key::Jitter;
	if (s == "loss") return Key::Loss;
	if (s == "drop_every") return Key::DropEvery;
	if (s == "outage") return Key::Outage;
	return std::nullopt;
}

// Sets one key's value on the rule; false for a value the key does not take.
inline bool SetValue(Rule& rule, Key key, std::string_view value) {
	switch (key) {
	case Key::Class: {
		std::optional<ClassFilter> c = ClassByName(value);
		if (c) rule.classes = *c;
		return c.has_value();
	}
	case Key::Delay:
	case Key::Jitter: {
		std::optional<uint64_t> ms = Unsigned(value, kMaxDelayMs);
		if (ms) (key == Key::Delay ? rule.delayMs : rule.jitterMs) = static_cast<uint32_t>(*ms);
		return ms.has_value();
	}
	case Key::Loss: {
		std::optional<uint32_t> loss = LossMillionths(value);
		if (loss) rule.lossMillionths = *loss;
		return loss.has_value();
	}
	case Key::DropEvery: {
		std::optional<uint64_t> n = Unsigned(value, kMaxDropEvery);
		if (n) rule.dropEvery = static_cast<uint32_t>(*n);
		return n.has_value();
	}
	case Key::Outage: {
		size_t plus = value.find('+');
		if (plus == std::string_view::npos) return false;
		std::optional<uint64_t> at = Unsigned(value.substr(0, plus), kMaxOutageMs);
		std::optional<uint64_t> len = Unsigned(value.substr(plus + 1), kMaxOutageMs);
		if (!at || !len || *len == 0) return false;
		rule.outages.push_back({*at, *len});
		return true;
	}
	}
	return false;
}

// rule := target ':' kv (',' kv)*. Every key but outage may appear once; outages add up.
inline bool ParseRule(std::string_view text, Rule& rule, std::string& why) {
	size_t colon = text.find(':');
	if (colon == std::string_view::npos) {
		why = "rule without ':'";
		return false;
	}
	std::string_view target = Trim(text.substr(0, colon));
	if (target == "*") {
		rule.target = kAnySeat;
	} else if (target.size() == 1 && target[0] >= '0' && target[0] < '0' + kMaxSeats) {
		rule.target = target[0] - '0';
	} else {
		why = "bad target '" + std::string(target) + "'";
		return false;
	}
	std::array<bool, kKeys> seen{};
	for (std::string_view kv : Split(text.substr(colon + 1), ',')) {
		kv = Trim(kv);
		size_t eq = kv.find('=');
		if (eq == std::string_view::npos) {
			why = "'" + std::string(kv) + "' is not key=value";
			return false;
		}
		std::string_view name = Trim(kv.substr(0, eq));
		std::string_view value = Trim(kv.substr(eq + 1));
		std::optional<Key> key = KeyByName(name);
		if (!key) {
			why = "unknown key '" + std::string(name) + "'";
			return false;
		}
		bool& once = seen[static_cast<size_t>(*key)];
		if (once && *key != Key::Outage) {
			why = "'" + std::string(name) + "' given twice";
			return false;
		}
		once = true;
		if (!SetValue(rule, *key, value)) {
			why = "bad value for '" + std::string(name) + "': '" + std::string(value) + "'";
			return false;
		}
	}
	return true;
}

inline void AppendLoss(std::string& out, uint32_t millionths) {
	out += std::to_string(millionths / 10000);
	uint32_t frac = millionths % 10000;
	if (!frac) return;
	std::string digits = std::to_string(frac);
	digits.insert(0, kLossDecimals - digits.size(), '0');
	while (digits.back() == '0') digits.pop_back();
	out += "." + digits;
}

} // namespace detail

// cfg := rule (';' rule)* (I7). The empty string (or only spaces) is the zero config: no rules, a pass-through.
// Spaces around tokens are ignored; anything else unexpected is refused, with the reason in *why.
inline std::optional<Config> Parse(std::string_view text, std::string* why = nullptr) {
	Config config;
	if (detail::Trim(text).empty()) return config;
	std::string reason;
	for (std::string_view part : detail::Split(text, ';')) {
		Rule rule;
		if (!detail::ParseRule(detail::Trim(part), rule, reason)) {
			if (why) *why = reason;
			return std::nullopt;
		}
		config.rules.push_back(std::move(rule));
	}
	return config;
}

// Every value spelled out in a fixed order, so the golden file checks both parsers field by field.
inline std::string Canonical(const Config& config) {
	std::string out;
	for (const Rule& r : config.rules) {
		if (!out.empty()) out += ';';
		out += r.target == kAnySeat ? std::string("*") : std::to_string(r.target);
		out += ":class=";
		out += detail::ClassName(r.classes);
		out += ",delay=" + std::to_string(r.delayMs) + ",jitter=" + std::to_string(r.jitterMs) + ",loss=";
		detail::AppendLoss(out, r.lossMillionths);
		out += ",drop_every=" + std::to_string(r.dropEvery);
		for (const Outage& o : r.outages) out += ",outage=" + std::to_string(o.atMs) + "+" + std::to_string(o.lenMs);
	}
	return out;
}

// The rule for a packet to dst of class c (see the header comment), or null for a pass-through.
inline const Rule* Select(const Config& config, int dst, ClassFilter c) {
	const Rule* best = nullptr;
	int bestScore = -1;
	for (const Rule& r : config.rules) {
		if (r.target != kAnySeat && r.target != dst) continue;
		if (r.classes != ClassFilter::All && r.classes != c) continue;
		int score = (r.target != kAnySeat ? 2 : 0) + (r.classes != ClassFilter::All ? 1 : 0);
		if (score >= bestScore) {
			best = &r;
			bestScore = score;
		}
	}
	return best;
}

// floor(u01(splitmix64(r)) * (jitter + 1)), I7's jitter draw.
inline uint64_t JitterDraw(uint64_t r, uint32_t jitterMs) {
	return static_cast<uint64_t>(std::floor(Unit(SplitMix64(r)) * (static_cast<double>(jitterMs) + 1.0)));
}

class Impairer {
public:
	Impairer(Config config, uint64_t seed, Arming arming = Arming::Manual)
		: config_(std::move(config)), seed_(seed), arming_(arming) {}

	static constexpr int LinkId(int src, int dst) { return src * kLinkStride + dst; }

	void Arm(int src, int dst, uint64_t nowMs) {
		LinkState& link = links_[Index(src, dst)];
		if (!link.armed) {
			link.armed = true;
			link.armedAtMs = nowMs;
		}
	}
	bool Armed(int src, int dst) const { return links_[Index(src, dst)].armed; }

	// One datagram from src to dst at nowMs: dropped, or due at dueMs (datagrams may overtake each other).
	Decision Datagram(int src, int dst, DatagramClass cls, uint64_t nowMs) {
		if (arming_ == Arming::FirstGgpo && cls == DatagramClass::Ggpo) Arm(src, dst, nowMs);
		const uint64_t L = static_cast<uint64_t>(LinkId(src, dst));
		LinkState& link = links_[Index(src, dst)];
		const uint64_t n = link.datagrams++;
		Decision d{false, nowMs};
		const Rule* rule = Select(config_, dst, detail::FilterOf(cls));
		if (!rule) return d;
		const uint64_t r = SplitMix64(seed_ ^ (L << 32) ^ n);
		if (link.armed) {
			const bool everyNth = rule->dropEvery && (n + 7 * L) % rule->dropEvery == 0;
			d.drop = everyNth || Unit(r) < rule->Loss() || InOutage(*rule, link, nowMs);
		}
		d.dueMs = nowMs + rule->delayMs + JitterDraw(r, rule->jitterMs);
		return d;
	}

	// One chunk of a reliable stream from src to dst at nowMs: never dropped, released in order.
	uint64_t StreamChunk(int src, int dst, uint64_t nowMs, StreamClock& clock) {
		const uint64_t L = static_cast<uint64_t>(LinkId(src, dst)) + kStreamLinkOffset;
		const uint64_t m = links_[Index(src, dst)].chunks++;
		uint64_t due = nowMs;
		if (const Rule* rule = Select(config_, dst, ClassFilter::Tcp)) {
			due += rule->delayMs + JitterDraw(SplitMix64(seed_ ^ (L << 32) ^ m), rule->jitterMs);
		}
		clock.prevDueMs = std::max(clock.prevDueMs, due);
		return clock.prevDueMs;
	}

	const Config& config() const { return config_; }

private:
	struct LinkState {
		uint64_t datagrams = 0;
		uint64_t chunks = 0;
		bool armed = false;
		uint64_t armedAtMs = 0;
	};

	// Seats are 0..5 (I1). Anything else is a caller bug that would share another link's counters, so it stops here
	// rather than producing a plausible but wrong network.
	static size_t Index(int src, int dst) {
		if (src < 0 || src >= kMaxSeats || dst < 0 || dst >= kMaxSeats) std::abort();
		return static_cast<size_t>(LinkId(src, dst));
	}

	static bool InOutage(const Rule& rule, const LinkState& link, uint64_t nowMs) {
		for (const Outage& o : rule.outages) {
			const uint64_t start = link.armedAtMs + o.atMs;
			if (nowMs >= start && nowMs < start + o.lenMs) return true;
		}
		return false;
	}

	Config config_;
	uint64_t seed_;
	Arming arming_;
	std::array<LinkState, kLinks> links_{};
};

} // namespace sfxt::impair
