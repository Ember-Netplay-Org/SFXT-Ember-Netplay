// The I7 impairment model (BUILD_PLAN §2 I7): the parser, the per-link decisions and the stream rule match
// tests/data/impair-golden.json bit for bit (the Rust bridge's src/impair.rs checks the same file), and the model's
// properties hold on their own: zero config passes everything, loss lands on its rate, jitter reorders, an outage drops
// its window, arming gates drops, streams keep their order. After a deliberate model change (a plan update first),
// rewrite the golden file with
//   SfxtImpairGoldenTest --write-golden <path to tests/data/impair-golden.json>
#include "impair.hxx"
#include "test_support.hxx"

#include <nlohmann/json.hpp>

#include <cmath>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

using namespace sfxt::impair;

namespace {

// The golden schedule: 4 seats at about 60 Hz, every ordered pair sends one datagram a tick and a stream chunk every
// third tick, until 1000 decisions. The first 20 ticks carry no GGPO (the lobby), so FirstGgpo arming has something to
// skip; manual arming arms each link at a tick of its own, so outages start at different times per link.
constexpr int kGoldenSeats = 4;
constexpr int kGoldenDecisions = 1000;
constexpr int kLobbyTicks = 20;
constexpr int kArmTick = 10;
constexpr int kStreamEvery = 3;

struct GoldenConfig {
	const char* name;
	const char* cfg;
	uint64_t seed;
	Arming arming;
};

// I7's three golden configs: plain, jitter + loss, outage + drop_every. Each also has a seat rule or a class rule, so
// the rule choice is in the vector too.
const GoldenConfig kGoldenConfigs[] = {
	{"plain", "*:delay=50", 1, Arming::Manual},
	{"jitter_loss", "*:delay=40,jitter=10,loss=3;1:class=ggpo,delay=60,jitter=20,loss=12.5", 0x9E3779B97F4A7C15ull,
		Arming::FirstGgpo},
	{"outage_drop_every", "*:delay=20,drop_every=7,outage=300+150,outage=600+60;0:class=tcp,delay=100,jitter=30;"
		"2:class=vdp,delay=5,loss=1", 7, Arming::Manual},
};

// Accepted spellings and the canonical form both parsers must print for them.
const char* const kAccepted[] = {
	"",
	"   ",
	"*:delay=50",
	" 1 : delay = 40 , jitter=8,loss=2 ; *:class=ggpo,delay=20",
	"2:loss=0.5",
	"3:loss=12.25",
	"4:loss=100",
	"0:loss=0.0001",
	"5:class=tcp,delay=100,jitter=30",
	"*:outage=5000+1500,outage=0+1,drop_every=7",
	"*:class=vdp,delay=0",
	"*:class=all,delay=007,loss=100.0000",
	"1:class=udp,jitter=60000",
};

// What both parsers refuse.
const char* const kRejected[] = {
	"*",
	"*:",
	"6:delay=1",
	"-1:delay=1",
	"x:delay=1",
	"12:delay=1",
	"01:delay=1",
	"*:delay",
	"*:delay=",
	"*:delay=-5",
	"*:delay=+5",
	"*:delay=60001",
	"*:jitter=0x10",
	"*:delay=5 0",
	"*:delay=1,delay=2",
	"*:loss=100.1",
	"*:loss=0.00001",
	"*:loss=1.",
	"*:loss=.5",
	"*:loss=1e2",
	"*:class=tcp2",
	"*:class=all,class=vdp",
	"*:burst=3",
	"*:outage=5",
	"*:outage=5+0",
	"*:outage=+5",
	"*:drop_every=1000001",
	"*:delay=1;",
	";*:delay=1",
	"*:delay=1;;1:delay=2",
	"*:delay=1,",
	"*:\tdelay=1",
};

const char* ClassText(DatagramClass c) {
	switch (c) {
	case DatagramClass::Vdp: return "vdp";
	case DatagramClass::Udp: return "udp";
	case DatagramClass::Ggpo: return "ggpo";
	}
	return "?";
}

Config MustParse(const char* text) {
	std::string why;
	std::optional<Config> config = Parse(text, &why);
	if (!config) std::fprintf(stderr, "'%s' refused: %s\n", text, why.c_str());
	CHECK(config.has_value());
	return *config;
}

// One golden config's events: [op, src, dst, class, now_ms, drop, due_ms] per row.
nlohmann::json GoldenEvents(const GoldenConfig& g) {
	Impairer impairer(MustParse(g.cfg), g.seed, g.arming);
	StreamClock clocks[kGoldenSeats][kGoldenSeats];
	nlohmann::json events = nlohmann::json::array();
	int decisions = 0;
	uint64_t now = 0;
	for (int tick = 0; decisions < kGoldenDecisions; ++tick) {
		now += tick % 3 == 0 ? 16 : 17;   // 50 ms per 3 ticks: 60 Hz in whole milliseconds
		for (int src = 0; src < kGoldenSeats && decisions < kGoldenDecisions; ++src) {
			for (int dst = 0; dst < kGoldenSeats && decisions < kGoldenDecisions; ++dst) {
				if (src == dst) continue;
				const int L = Impairer::LinkId(src, dst);
				if (g.arming == Arming::Manual && tick == kArmTick + L % 5) {
					impairer.Arm(src, dst, now);
					events.push_back({"arm", src, dst, "-", now, false, 0});
				}
				DatagramClass cls = tick < kLobbyTicks ? (tick % 2 ? DatagramClass::Udp : DatagramClass::Vdp)
					: (L + tick) % 4 == 0 ? DatagramClass::Vdp : DatagramClass::Ggpo;
				Decision d = impairer.Datagram(src, dst, cls, now);
				events.push_back({"datagram", src, dst, ClassText(cls), now, d.drop, d.dueMs});
				++decisions;
				if (tick % kStreamEvery == 0 && decisions < kGoldenDecisions) {
					uint64_t due = impairer.StreamChunk(src, dst, now, clocks[src][dst]);
					events.push_back({"stream", src, dst, "tcp", now, false, due});
					++decisions;
				}
			}
		}
	}
	return events;
}

nlohmann::json Golden() {
	nlohmann::json parse = nlohmann::json::array();
	for (const char* text : kAccepted) parse.push_back({{"cfg", text}, {"canonical", Canonical(MustParse(text))}});
	nlohmann::json reject = nlohmann::json::array();
	for (const char* text : kRejected) reject.push_back(text);
	nlohmann::json configs = nlohmann::json::array();
	for (const GoldenConfig& g : kGoldenConfigs) {
		configs.push_back({{"name", g.name}, {"cfg", g.cfg}, {"seed", g.seed},
			{"arming", g.arming == Arming::Manual ? "manual" : "first_ggpo"}, {"events", GoldenEvents(g)}});
	}
	return {{"spec", "BUILD_PLAN.md I7, impairment model"},
		{"columns", {"op", "src", "dst", "class", "now_ms", "drop", "due_ms"}}, {"parse", parse}, {"reject", reject},
		{"configs", configs}};
}

// One event row per line, so a model change shows up as a readable diff of the rows that moved.
std::string GoldenText(const nlohmann::json& golden) {
	std::string out = "{\n";
	for (const char* key : {"spec", "columns", "parse", "reject"}) {
		out += "  \"" + std::string(key) + "\": " + golden[key].dump() + ",\n";
	}
	out += "  \"configs\": [\n";
	for (size_t c = 0; c < golden["configs"].size(); ++c) {
		const nlohmann::json& config = golden["configs"][c];
		out += "    {\"name\": " + config["name"].dump() + ", \"cfg\": " + config["cfg"].dump() + ", \"seed\": " +
			config["seed"].dump() + ", \"arming\": " + config["arming"].dump() + ", \"events\": [\n";
		const nlohmann::json& events = config["events"];
		for (size_t i = 0; i < events.size(); ++i) {
			out += "      " + events[i].dump() + (i + 1 < events.size() ? ",\n" : "\n");
		}
		out += std::string("    ]}") + (c + 1 < golden["configs"].size() ? ",\n" : "\n");
	}
	out += "  ]\n}\n";
	return out;
}

void MatchesGolden() {
	std::ifstream in(sfxt_test::DataPath("impair-golden.json"));
	CHECK(in.good());
	nlohmann::json file = nlohmann::json::parse(in, nullptr, false);
	CHECK(!file.is_discarded());
	nlohmann::json now = Golden();
	if (file == now) return;
	// Name the first row that moved, so a failure says which part of the model changed.
	for (const char* list : {"parse", "reject"}) {
		if (file[list] != now[list]) std::fprintf(stderr, "golden %s differs:\n  file %s\n  now  %s\n", list,
			file[list].dump().c_str(), now[list].dump().c_str());
	}
	for (size_t c = 0; c < now["configs"].size(); ++c) {
		const nlohmann::json& want = now["configs"][c]["events"];
		const nlohmann::json& have = file["configs"][c]["events"];
		for (size_t i = 0; i < want.size(); ++i) {
			if (i >= have.size() || have[i] != want[i]) {
				std::fprintf(stderr, "golden %s event %zu differs:\n  file %s\n  now  %s\n",
					now["configs"][c]["name"].get<std::string>().c_str(), i,
					i < have.size() ? have[i].dump().c_str() : "(missing)", want[i].dump().c_str());
				break;
			}
		}
	}
	CHECK(file == now);
}

void ParserAcceptsAndRefuses() {
	for (const char* text : kAccepted) {
		// The canonical form is itself accepted and stable.
		std::string canonical = Canonical(MustParse(text));
		CHECK_EQ(Canonical(MustParse(canonical.c_str())), canonical);
	}
	for (const char* text : kRejected) {
		std::string why;
		if (Parse(text, &why)) std::fprintf(stderr, "'%s' was accepted\n", text);
		CHECK(!Parse(text, &why).has_value());
		CHECK(!why.empty());
	}
	Config c = MustParse(" 1 : delay = 40 , jitter=8,loss=2 ; *:class=ggpo,delay=20");
	CHECK_EQ(c.rules.size(), 2u);
	CHECK_EQ(c.rules[0].target, 1);
	CHECK_EQ(c.rules[0].delayMs, 40u);
	CHECK_EQ(c.rules[0].jitterMs, 8u);
	CHECK_EQ(c.rules[0].lossMillionths, 20000u);
	CHECK(c.rules[0].Loss() == 0.02);   // percent on the CLI, probability inside (D8)
	CHECK_EQ(c.rules[1].target, kAnySeat);
	CHECK_EQ(c.rules[1].classes, ClassFilter::Ggpo);
	CHECK_EQ(MustParse("*:loss=0.0001").rules[0].lossMillionths, 1u);
}

void RuleChoice() {
	Config c = MustParse("*:delay=1;*:class=ggpo,delay=2;3:delay=3;3:class=ggpo,delay=4;*:delay=5");
	// The seat beats '*', a named class beats all, and the later of two equals wins.
	CHECK_EQ(Select(c, 3, ClassFilter::Ggpo)->delayMs, 4u);
	CHECK_EQ(Select(c, 3, ClassFilter::Vdp)->delayMs, 3u);
	CHECK_EQ(Select(c, 1, ClassFilter::Ggpo)->delayMs, 2u);
	CHECK_EQ(Select(c, 1, ClassFilter::Udp)->delayMs, 5u);
	CHECK(Select(MustParse("2:delay=9"), 1, ClassFilter::Vdp) == nullptr);
}

void ZeroConfigPassesThrough() {
	Impairer impairer(MustParse(""), 42);
	StreamClock clock;
	for (uint64_t i = 0; i < 1000; ++i) {
		impairer.Arm(0, 1, 0);
		Decision d = impairer.Datagram(0, 1, static_cast<DatagramClass>(i % 3), i);
		CHECK(!d.drop);
		CHECK_EQ(d.dueMs, i);
		CHECK_EQ(impairer.StreamChunk(0, 1, i, clock), i);
	}
	// A rule for another seat leaves this one alone.
	Impairer other(MustParse("2:delay=50,loss=100"), 42);
	other.Arm(0, 1, 0);
	Decision d = other.Datagram(0, 1, DatagramClass::Ggpo, 7);
	CHECK(!d.drop);
	CHECK_EQ(d.dueMs, 7u);
}

void LossLandsOnItsRate() {
	for (const char* cfg : {"*:loss=1", "*:loss=3", "*:loss=12.5"}) {
		Impairer impairer(MustParse(cfg), 1234);
		const int packets = 100000;
		impairer.Arm(1, 2, 0);
		int dropped = 0;
		for (int i = 0; i < packets; ++i) dropped += impairer.Datagram(1, 2, DatagramClass::Ggpo, i).drop;
		double rate = static_cast<double>(dropped) / packets;
		double want = impairer.config().rules[0].Loss();
		if (std::fabs(rate - want) > 0.005) std::fprintf(stderr, "%s: rate %.4f\n", cfg, rate);
		CHECK(std::fabs(rate - want) <= 0.005);
	}
	Impairer all(MustParse("*:loss=100"), 9);
	all.Arm(0, 1, 0);
	for (int i = 0; i < 1000; ++i) CHECK(all.Datagram(0, 1, DatagramClass::Vdp, i).drop);
}

void JitterStaysInRangeAndReorders() {
	Impairer impairer(MustParse("*:delay=50,jitter=10"), 5);
	bool reordered = false;
	bool sawMin = false, sawMax = false;
	uint64_t lastDue = 0;
	for (uint64_t now = 0; now < 2000; ++now) {
		Decision d = impairer.Datagram(2, 0, DatagramClass::Ggpo, now);
		CHECK(d.dueMs >= now + 50 && d.dueMs <= now + 60);
		sawMin = sawMin || d.dueMs == now + 50;
		sawMax = sawMax || d.dueMs == now + 60;
		reordered = reordered || d.dueMs < lastDue;
		lastDue = d.dueMs;
	}
	CHECK(sawMin && sawMax);   // jitter + 1 values, both ends reachable
	CHECK(reordered);
}

void ArmingGatesDropsOnly() {
	Impairer manual(MustParse("*:delay=30,loss=100"), 3);
	Decision before = manual.Datagram(0, 1, DatagramClass::Ggpo, 10);
	CHECK(!before.drop);
	CHECK_EQ(before.dueMs, 40u);   // the delay applies before arming
	manual.Arm(0, 1, 20);
	CHECK(manual.Datagram(0, 1, DatagramClass::Ggpo, 20).drop);
	CHECK(!manual.Armed(1, 0));    // per link and per direction

	Impairer first(MustParse("*:loss=100"), 3, Arming::FirstGgpo);
	CHECK(!first.Datagram(0, 1, DatagramClass::Vdp, 0).drop);
	CHECK(first.Datagram(0, 1, DatagramClass::Ggpo, 1).drop);   // the arming datagram is itself armed
	CHECK(first.Datagram(0, 1, DatagramClass::Vdp, 2).drop);
	CHECK(!first.Datagram(1, 0, DatagramClass::Vdp, 3).drop);
}

void OutageDropsItsWindow() {
	Impairer impairer(MustParse("*:outage=100+50"), 11);
	impairer.Arm(0, 2, 1000);
	impairer.Arm(0, 2, 5000);   // a second Arm keeps the first time
	for (uint64_t now = 1000; now < 1300; ++now) {
		bool inWindow = now >= 1100 && now < 1150;
		CHECK_EQ(impairer.Datagram(0, 2, DatagramClass::Udp, now).drop, inWindow);
	}
}

void DropEveryCountsPerLink() {
	Impairer impairer(MustParse("*:drop_every=5"), 0);
	impairer.Arm(1, 3, 0);
	const uint64_t L = Impairer::LinkId(1, 3);
	for (uint64_t n = 0; n < 100; ++n) {
		CHECK_EQ(impairer.Datagram(1, 3, DatagramClass::Vdp, n).drop, (n + 7 * L) % 5 == 0);
	}
}

void StreamsKeepOrderAndNeverDrop() {
	Impairer impairer(MustParse("*:class=tcp,delay=40,jitter=30,loss=100,drop_every=1,outage=0+100000"), 8);
	impairer.Arm(0, 1, 0);
	StreamClock clock;
	uint64_t last = 0;
	bool held = false;
	for (uint64_t now = 0; now < 3000; now += 5) {
		uint64_t due = impairer.StreamChunk(0, 1, now, clock);
		CHECK(due >= now + 40 && due <= now + 70);
		CHECK(due >= last);
		held = held || due == last;   // a chunk waited for the one before it
		last = due;
	}
	CHECK(held);
}

} // namespace

int main(int argc, char** argv) {
	if (argc == 3 && std::strcmp(argv[1], "--write-golden") == 0) {
		std::ofstream out(argv[2], std::ios::binary);
		out << GoldenText(Golden());
		CHECK(out.good());
		std::printf("wrote %s\n", argv[2]);
		return 0;
	}
	ParserAcceptsAndRefuses();
	RuleChoice();
	ZeroConfigPassesThrough();
	LossLandsOnItsRate();
	JitterStaysInRangeAndReorders();
	ArmingGatesDropsOnly();
	OutageDropsItsWindow();
	DropEveryCountsPerLink();
	StreamsKeepOrderAndNeverDrop();
	MatchesGolden();
	std::puts("Impairment model passed");
	return 0;
}
