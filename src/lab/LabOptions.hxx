#pragma once

// The in-game lab's switches (docs/design/EMBER_ROLLBACK_CORE.md sections 4.10 and 7, rung R2; docs/guides/DEV_SWITCHES.md),
// read once when the process starts. SFXT_SYNCTEST is the one that matters: with it set, the rollback core owns every
// lab battle of this process and the sidecar's own netcode is not installed (src/sfxt/Sidecar.cxx, ChooseBattleOwner).
//
//   SFXT_SYNCTEST=<N>[,<seed>][,mispredict][,everyframe]
//                                            N 1..8: the synctest's depth (a check every N frames, N deep; with a seed,
//                                            random spacing and depth 1..N); everyframe: frames that ignore the inputs
//                                            (intros, KOs, round and floor changes) are restored too, which GGPO never does; 0: the reference run, every frame saved and
//                                            none restored (same bot, same seed: the frames a synctest run must equal)
//   SFXT_LAB_BOT=<profile>[,<seed>]          LabBot's profile (standard, fireballs, supers, crossarts, pandora, assault,
//                                            tags, throws, corner, idle, taunt: LabBot.hxx), seed
//   SFXT_LAB_SEED=<hex>                      the battle's seed (sim stream, effects and stage streams; the fighters' seed
//                                            base is the developer launch's, SFXT_FORCE_SEED), default 5EED0000; battle n of
//                                            a run (MATCHES=n) plays this and the bot's seed moved on by n - 1 steps
//   SFXT_LAB_X1=1                            the frame key's lines (x1: clock, save, restore), a Vfx census per save/load
//   SFXT_LAB_DISCOVER=<f>,<f>...             CoverageAudit's discovery after these fight frames (coverage: lines)
//   SFXT_LAB_BYTES=1                         every save keeps its hashed bytes: a mismatch names byte ranges and dumps
//   SFXT_LAB_SHOTS=<a>-<b>[,<c>-<d>...]      before each of these battle frames the lab waits for a screenshot
//                                            (<data dir>\shot-request.txt holds the frame; the run script deletes it)
//   SFXT_LAB_HITCH_MS=<ms>                   a frame slower than this is logged with its parts (default 12)
//   SFXT_LAB_SOUND=1                         the sound module's lines (sound:), measure lines included
//   SFXT_LAB_CRASH=<frame>                   a deliberate access violation before that battle frame: the lab's crash
//                                            path ends the process with no dialog (a run script's check)
//   SFXT_LAB_VFX=1                           a line whenever the battle's live Vfx objects grow by 3 or more in a frame
//                                            (hits, fireballs: where to point SFXT_LAB_SHOTS)
//   SFXT_LAB_FRAMES=1|2                      the frame record (lab/FrameRecord.hxx): every frame's hashes per scope and
//                                            part, its inputs and RNG stream to <data dir>rames-<battle>.txt, for
//                                            tools/refdiff.py; 2 adds every entry's own hash
//   SFXT_LAB_FRAME_DUMPS=<a>-<b>[,...]       with the record: both scopes' hashed bytes of these frames as state dumps
//   SFXT_LAB_GAUGE=full                      each team's Cross Gauge at three bars before every update (lab/TeamWatch): the
//                                            bot's Super Arts, Cross Arts and Cross Assaults happen
//   SFXT_LAB_INTRO_SKIP=both|p1|p2           the intro-skip asks in the frames whose inputs the battle ignores (the
//                                            intro's, until the first fight frame): both players ask, or one only (the
//                                            intro must then play out). The asks are stamped with the first such frame.
//   SFXT_LAB_STREAM=<frame>,<count>          with SFXT_GRAB=1: at that battle frame the lab asks the grab for a stream of
//                                            <count> presented frames (<data dir>\grabs\lab-b<battle>-n<depth>.frames),
//                                            each tagged with the battle frame it shows, for tools/frame-pair.py (a
//                                            synctest run against its reference run: the same battle frame must look the
//                                            same)
//   SFXT_LAB_SLOTS=<mask>                    the input slots the bot plays (decimal mask, 1 to 15: 1 slot 0, 2 slot 1, 4
//                                            slot 2, 8 slot 3); the others read 0. With two humans a side
//                                            (SFXT_FORCE_PAIRS=1 Scramble, =tag Tag) slot k plays fighter k: which fighter
//                                            each slot drives, and what an off-screen partner's input does (coverage's
//                                            "moves fighter k" and "point frames fighter k"; docs/design/EMBER_2V2.md section 1)
//   SFXT_LAB_TRACE=<a>-<b>[,...]             every Vfx spawn and kill and Eva creation and destruction in the updates of
//                                            these battle frames, both plays, with callers (lab/EffectTrace.hxx), and
//                                            the Vfx arena words those updates and their restores change (ArenaWatch)
//
// Includes: the standard library only (tested on its own).

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "lab/DevFault.hxx"
#include "lab/LabBot.hxx"

namespace sfxt::lab {

// The developer switches a lab build reads outside the lab's own battles too (docs/guides/DEV_SWITCHES.md): a room's
// match and the frame pump. Read here, so every switch of a lab build has one parser.
//
//   SFXT_NETPLAY_BOT=<profile>[,<seed>]      this machine's side of a room's match played by LabBot (lab/NetplayBot)
//   SFXT_LAB_FRAMES, SFXT_LAB_FRAME_DUMPS    the frame record (above), of the lab's battles or a room's match's saves
//                                            (lab/NetplayRecord)
//   SFXT_PRESENT_PROBE=1|2                   what each presented frame shows across a rollback (lab/PresentProbe); 2 also
//                                            writes its pictures to the data folder
//   SFXT_LAB_SOUND=1                         the sound module's lines (above), in the lab or a room's match
//   SFXT_DEV_FAULT=<kind>[,<seconds>]        a fault on purpose (lab/DevFault.hxx)
//   SFXT_DEV_DESYNC=<frame>[:<part>]         a forced desync: this copy's checkpoint hashes from that GGPO frame on are
//                                            changed (ember/SfxtVerification), so both copies' checks find a mismatch;
//                                            with a part's name as the report gives it ("E12 camera"), that part's sum
//                                            too, so the reports name exactly it; this copy's report is titled as a test,
//                                            the other copy cannot know it is one (turn its problem reports off;
//                                            docs/design/DESYNC_REPORTS.md in the library)
struct DevSwitches {
	std::optional<BotChoice> netplayBot;
	int frameRecord = 0;                         // 0 off, 1 sums, 2 sums and entries
	std::vector<std::pair<int, int>> frameDumps; // battle frame ranges, inclusive
	int presentProbe = 0;                        // 0 off
	bool soundLines = false;
	std::optional<DevFaultPlan> fault;
	int desyncFrom = -1;                         // SFXT_DEV_DESYNC; -1 off
	std::string desyncPart;                      // SFXT_DEV_DESYNC's part; empty: the hashes alone
};

struct LabOptions {
	int distance = 0;               // 0: reference run
	std::uint32_t scheduleSeed = 0; // 0: a check every `distance` frames
	bool mispredict = false;
	bool inputsIgnoredToo = false;  // everyframe: loads of frames that ignore the inputs too
	BotProfile bot = BotProfile::Standard;
	std::uint32_t botSeed = 1;
	std::uint32_t battleSeed = 0x5EED0000u;
	bool x1 = false;
	std::vector<int> discoverAt;                    // fight frames, ascending
	bool keepBytes = false;
	std::vector<std::pair<int, int>> shots;         // battle frame ranges, inclusive
	double hitchMs = 12.0;
	bool vfxLines = false;
	int crashAt = -1;                               // SFXT_LAB_CRASH: a deliberate crash before this frame
	DevSwitches dev;                                // the frame record and the sound lines among them
	std::vector<std::pair<int, int>> trace;         // SFXT_LAB_TRACE: battle frame ranges, inclusive
	bool gaugeFull = false;                         // SFXT_LAB_GAUGE=full
	// SFXT_LAB_INTRO_SKIP: which sides' intro-skip asks the frames carry until the first fight frame.
	struct IntroAsks {
		bool p1 = false, p2 = false;
		bool Asks(int side) const { return side == 0 ? p1 : p2; }
		bool Any() const { return p1 || p2; }
	};
	IntroAsks introSkip;
	std::uint8_t botSlots = 0x0F;                   // SFXT_LAB_SLOTS: the input slots the bot plays; the others read 0
	struct Stream {
		int frame = 0, count = 0;
	};
	std::optional<Stream> stream;                   // SFXT_LAB_STREAM

	bool Shoots(int frame) const;
};

// A switch's value, or null when it is not set.
using Environment = std::function<const char*(const char* name)>;

// Whether this process runs the lab at all (SFXT_SYNCTEST set).
bool SyncTestRequested(const Environment& env);
// The options, or the reason a switch was not understood (the developer switches among them included).
std::optional<LabOptions> ReadLabOptions(const Environment& env, std::string* why);
// The developer switches outside the lab's battles; a switch not understood stays off and *why says which (empty when
// every switch set was understood).
DevSwitches ReadDevSwitches(const Environment& env, std::string* why);

} // namespace sfxt::lab
