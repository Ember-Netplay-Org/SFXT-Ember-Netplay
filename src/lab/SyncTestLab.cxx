#include "lab/SyncTestLab.hxx"

#include <chrono>
#include <thread>
#include <utility>
#include <variant>

#include "lab/CoverageAudit.hxx"
#include "lab/StateDump.hxx"

namespace sfxt::lab {
namespace {

// The sound module logs through a plain function: the one lab of the process is where its lines go.
netplay::LogSink* s_soundSink;
void SoundLine(const char* line) {
	if (s_soundSink && *s_soundSink) (*s_soundSink)(line);
}

const char* Describe(game::HookStatus status) {
	switch (status) {
	case game::HookStatus::Ok: return "ok";
	case game::HookStatus::AlreadyCommitted: return "already committed";
	case game::HookStatus::TargetMismatch: return "a target is not what the table expects (prologue or slot)";
	case game::HookStatus::SlotWriteFailed: return "a vftable page could not be written";
	case game::HookStatus::AttachFailed: return "Detours refused a target";
	case game::HookStatus::CommitFailed: return "the transaction failed";
	}
	return "?";
}

const char* Describe(netplay::SyncTester::Verdict verdict) {
	switch (verdict) {
	case netplay::SyncTester::Verdict::Clean: return "clean";
	case netplay::SyncTester::Verdict::ReplayMismatch: return "a replayed frame differs";
	case netplay::SyncTester::Verdict::RestoreMismatch: return "the restored state differs from the save";
	case netplay::SyncTester::Verdict::GameFailure: return "the game failed";
	}
	return "?";
}

double MsSince(std::chrono::steady_clock::time_point start) {
	return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

constexpr unsigned kHitchLinesAtMost = 200;
constexpr int kReferenceSlots = 4;
constexpr auto kShotWait = std::chrono::seconds(8);
constexpr std::size_t kControl8 = 8 * 4, kControl9 = 9 * 4; // System +0x54 words [8] and [9] (X8: substeps per update)

} // namespace

SyncTestLab* SyncTestLab::Install(const LabOptions& options, netplay::LogSink log, TakeLabBattle takeLabBattle,
                                  std::filesystem::path dataDir, std::string* why) {
	const game::DetectResult build = game::Detect(game::MainImage());
	if (const game::DetectError* error = std::get_if<game::DetectError>(&build)) {
		*why = game::Describe(*error);
		return nullptr;
	}
	const game::BattleAddresses* addresses = game::BattleAddressesFor(std::get<game::ExeBuild>(build));
	if (!addresses) {
		*why = "no address table for this exe build";
		return nullptr;
	}
	netplay::Logf(log, "lab: %s exe", game::Name(std::get<game::ExeBuild>(build)));
	std::unique_ptr<SyncTestLab> lab(new SyncTestLab(options, std::move(log), takeLabBattle, std::move(dataDir), *addresses));
	if (!lab->Hook(why)) return nullptr;
	return lab.release();
}

bool InstallSyncTestLab(const LabOptions& options, netplay::LogSink log, TakeLabBattle takeLabBattle, std::filesystem::path dataDir,
                        std::string* why) {
	return SyncTestLab::Install(options, std::move(log), takeLabBattle, std::move(dataDir), why) != nullptr;
}

SyncTestLab::SyncTestLab(const LabOptions& options, netplay::LogSink log, TakeLabBattle takeLabBattle,
                         std::filesystem::path dataDir, const game::BattleAddresses& addresses)
	: options_(options), log_(std::move(log)), takeLabBattle_(takeLabBattle), dataDir_(std::move(dataDir)), addresses_(&addresses) {}

// The composition, in the order of EMBER_ROLLBACK_INGAME.md section 0: every hook collected, verified and committed in one
// transaction, then the battle's objects over them.
bool SyncTestLab::Hook(std::string* why) {
	const game::BattleAddresses& a = *addresses_;
	game::InstallBattleDriver(hooks_, a);
	pads_.InstallInto(hooks_, a);
	sound_.InstallInto(hooks_, a);
	hud_.InstallInto(hooks_, a);
	effects_.InstallInto(hooks_, a);
	const bool camera = patches_.InstallInto(hooks_, a);
	const game::HookResult hooked = hooks_.Commit();
	if (!hooked) {
		*why = std::string("hooks not installed: ") + Describe(hooked.status) + " at " + hooked.hook + " (detours " +
		       std::to_string(hooked.detours) + ")";
		return false;
	}
	netplay::Logf(log_, "lab: %zu hooks verified and committed in one transaction%s", hooks_.Size(),
	              camera ? "" : "; R25 site not found: battles keep the game's projectile camera clamp");
	s_soundSink = &log_;
	if (options_.soundLines) sound_.SetLog(&SoundLine, true);
	engine_.emplace(a);
	game_.emplace(a, battle::GameModules{*engine_, pads_, sound_, hud_, effects_, patches_}, log_);
	game_->SetStepClock(&clock_);
	game_->KeepImageBytes(options_.keepBytes);
	probe_.emplace(*game_, clock_, log_, options_.x1);
	game::SetBattleDriver(this);
	netplay::Logf(log_, "lab: the rollback core owns lab battles: synctest depth %d%s%s, bot %s seed %u, battle seed %08x",
	              options_.distance, options_.scheduleSeed ? " random schedule" : "", options_.mispredict ? " mispredict" : "",
	              Name(options_.bot), options_.botSeed, options_.battleSeed);
	return true;
}

int SyncTestLab::Update(game::BattleUpdate& update) {
	if (takeLabBattle_()) {
		if (system_) End("a new lab battle on the same System (a rematch)");
		Begin(update.System());
	}
	if (!system_ || update.System() != system_) return update.RunOriginal();
	return Frame();
}

void SyncTestLab::BattleGone(void* system) {
	if (system == system_) End("its System is gone");
}

void SyncTestLab::Begin(void* system) {
	++battles_;
	std::string why;
	if (!game_->Bind(system, options_.battleSeed, &why)) {
		netplay::Logf(log_, "lab: battle %u not bound (%s): it runs the game's own update", battles_, why.c_str());
		return;
	}
	system_ = system;
	probe_->Begin(system, *addresses_);
	clock_.Reset();
	frame_ = fightFrames_ = 0;
	nextDiscovery_ = 0;
	resultTaken_ = false;
	bot_.emplace(options_.bot, options_.botSeed);
	lastClock_ = View().SpawnClock();
	control_[0] = control_[1] = 0xFFFFFFFFu;
	WatchControl();
	if (options_.distance > 0) {
		tester_.emplace(*probe_, netplay::SyncTester::Config{options_.distance, options_.scheduleSeed, options_.mispredict, 1, false});
		if (tester_->FirstMismatch().verdict != netplay::SyncTester::Verdict::Clean) return Mismatch();
	} else if (!probe_->PrepareSlots(kReferenceSlots, &why) || !probe_->Save(0, 0)) {
		netplay::Logf(log_, "lab: the reference run cannot save (%s)", why.c_str());
		return End("no reference saves");
	}
	netplay::Logf(log_, "lab: battle %u bound (System %p): %s", battles_, system, options_.distance ? "synctest" : "reference run");
}

void SyncTestLab::End(const char* why) {
	if (!system_) return;
	netplay::Logf(log_, "lab: battle %u ends (%s) after %d frames, %d of them fight frames; %u mismatches so far, %u hitches",
	              battles_, why, frame_, fightFrames_, mismatches_, hitches_);
	if (tester_) {
		const netplay::SyncTester::Stats& st = tester_->Statistics();
		netplay::Logf(log_, "lab: synctest checks %d, compared %llu, deepest %d, loads %llu", st.checks,
		              static_cast<unsigned long long>(st.compared), st.deepest, static_cast<unsigned long long>(probe_->Loads()));
	}
	const auto& depths = probe_->Depths();
	for (std::size_t d = 0; d < depths.size(); ++d) {
		if (depths[d].checks)
			netplay::Logf(log_, "lab: depth %zu: %llu checks, %llu frames replayed", d, static_cast<unsigned long long>(depths[d].checks),
			              static_cast<unsigned long long>(depths[d].frames));
	}
	netplay::Logf(log_, "%s", clock_.BattleLine().c_str());
	tester_.reset();
	bot_.reset();
	system_ = nullptr;
	game_->Unbind();
}

int SyncTestLab::Frame() {
	if (options_.Shoots(frame_)) WaitForShot();
	const auto start = std::chrono::steady_clock::now();
	const std::int32_t clockBefore = View().SpawnClock();
	const std::array<std::uint16_t, LabBot::kSlots> pads = bot_->Next();
	netplay::FrameInputs inputs{};
	for (std::size_t slot = 0; slot < pads.size(); ++slot) inputs.machine[slot].pad[0] = pads[slot];
	const bool fight = !probe_->InputsIgnored();
	if (tester_) {
		if (!tester_->Step(inputs)) {
			const int result = game_->LastUpdateResult();
			Mismatch();
			return result;
		}
	} else {
		probe_->Advance(netplay::GameInputs(inputs, !fight), netplay::FramePass::Live);
		probe_->Save((frame_ + 1) % kReferenceSlots, frame_ + 1);
	}
	++frame_;
	fightFrames_ += fight ? 1 : 0;
	probe_->AfterFrame();
	if (!resultTaken_) resultTaken_ = game_->TakeConfirmedResult(frame_ - 1).has_value();
	const int result = game_->LastUpdateResult();
	AfterFrame(clockBefore, MsSince(start));
	return result;
}

void SyncTestLab::AfterFrame(std::int32_t clockBefore, double ms) {
	const std::int32_t clockAfter = View().SpawnClock();
	if (options_.x1) netplay::Logf(log_, "x1: clock %d before %d after %d", frame_ - 1, clockBefore, clockAfter);
	WatchClock(clockBefore, clockAfter);
	WatchControl();
	if (nextDiscovery_ < options_.discoverAt.size() && fightFrames_ >= options_.discoverAt[nextDiscovery_]) {
		++nextDiscovery_;
		Discover();
	}
	if (ms > options_.hitchMs && hitches_++ < kHitchLinesAtMost)
		netplay::Logf(log_, "hitch: frame %d %.2f ms (%s)", frame_ - 1, ms, clock_.Parts().c_str());
	if (clock_.Frame(ms)) netplay::Logf(log_, "%s at frame %d", clock_.WindowLine().c_str(), frame_);
}

// X1: the clock moves by one on a running update, stands still on a paused one, and goes back to 0 only at a round
// restart, after which the key saved before it must no longer be held (MementosHold).
void SyncTestLab::WatchClock(std::int32_t before, std::int32_t after) {
	if (after < before) {
		const game::FrameKey previous = probe_->PreviousLiveKey();
		netplay::Logf(log_, "x1: round restart at frame %d: clock %d -> %d; key {%u,%d} before it %s", frame_ - 1, before, after,
		              previous.lo, static_cast<std::int32_t>(previous.hi),
		              game::MementosHold(View(), previous) ? "STILL HELD (a load could cross the restart)" : "no longer held");
	} else if (after - before > 1) {
		netplay::Logf(log_, "x1: the clock moved %d in one update at frame %d (more than one substep)", after - before, frame_ - 1);
	}
	lastClock_ = after;
}

// X8: System +0x54 words [8] and [9] (1 and 1 when an update runs one substep), at the bind and whenever they change.
void SyncTestLab::WatchControl() {
	const std::uint8_t* control = View().Control();
	if (!control) return;
	const std::uint32_t w8 = *reinterpret_cast<const std::uint32_t*>(control + kControl8);
	const std::uint32_t w9 = *reinterpret_cast<const std::uint32_t*>(control + kControl9);
	if (w8 == control_[0] && w9 == control_[1]) return;
	control_[0] = w8;
	control_[1] = w9;
	netplay::Logf(log_, "x8: control [8] %u [9] %u at frame %d", w8, w9, frame_);
}

void SyncTestLab::Discover() {
	const Discovery d = DiscoverChangingWords(View());
	netplay::Logf(log_, "coverage: discovery at fight frame %d (frame %d): %zu classes, %d unknown rings, %d unreadable", fightFrames_,
	              frame_, d.classes.size(), d.unknownRings, d.unreadable);
	for (const ClassDiscovery& c : d.classes) netplay::Logf(log_, "%s", Describe(c).c_str());
}

void SyncTestLab::Mismatch() {
	++mismatches_;
	const netplay::SyncTester::Report& r = tester_->FirstMismatch();
	netplay::Logf(log_, "lab: MISMATCH (%s) at frame %d, depth %d, %d fight frames in: %s", Describe(r.verdict), r.frame, r.depth,
	              fightFrames_, r.detail.c_str());
	const battle::BattleImages& images = game_->Images();
	if (options_.keepBytes && r.verdict != netplay::SyncTester::Verdict::GameFailure) {
		netplay::Logf(log_, "lab: bytes: %s",
		              images.DescribeBytes(netplay::SyncTester::kSavedTag, netplay::SyncTester::kReplayedTag).c_str());
		for (const auto& [tag, label] : {std::pair{netplay::SyncTester::kSavedTag, "first"}, std::pair{netplay::SyncTester::kReplayedTag, "replayed"}}) {
			const std::filesystem::path path = dataDir_ / ("state-" + std::to_string(r.frame) + "-" + label + ".txt");
			const std::vector<battle::ImagePart> parts = images.Parts(tag);
			const bool written = WriteStateDump(path, FormatStateDump(r.frame, label, parts));
			netplay::Logf(log_, "lab: state dump %s %s", path.filename().string().c_str(), written ? "written" : "NOT written");
		}
	}
	End("a mismatch: the rest of the battle runs the game's own update");
}

// SFXT_LAB_SHOTS: the run script grabs the window while the lab waits before this frame (the screen shows the frame
// before it). The handshake is a file the lab writes and the script deletes.
void SyncTestLab::WaitForShot() {
	const std::filesystem::path request = dataDir_ / "shot-request.txt";
	if (!WriteStateDump(request, std::to_string(frame_) + "\n")) return;
	const auto until = std::chrono::steady_clock::now() + kShotWait;
	std::error_code error;
	while (std::filesystem::exists(request, error) && std::chrono::steady_clock::now() < until)
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	if (std::filesystem::exists(request, error)) {
		std::filesystem::remove(request, error);
		netplay::Logf(log_, "lab: no screenshot taken before frame %d", frame_);
	}
}

} // namespace sfxt::lab
