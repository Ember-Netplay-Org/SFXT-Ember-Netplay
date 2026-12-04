#include "lab/SyncTestLab.hxx"

#include <windows.h>

#include <algorithm>
#include <cstddef>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <thread>
#include <utility>
#include <variant>

#include "game/battle/VfxCensus.hxx"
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

// A lab process never shows the maintainer an error box: the system's dialogs are off for it, and an access violation in
// the module that holds the lab (ours: no code of it handles one) ends the process at once, after the sidecar's own
// vectored handler (registered first, so called first) has logged and flushed the crash line.
constexpr UINT kLabCrashExit = 0xC0DE0C4A;
LONG CALLBACK EndOnOwnCrash(EXCEPTION_POINTERS* info) {
	if (info->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION) return EXCEPTION_CONTINUE_SEARCH;
	HMODULE faulting = nullptr, ours = nullptr;
	const DWORD flags = GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT;
	GetModuleHandleExA(flags, static_cast<LPCSTR>(info->ExceptionRecord->ExceptionAddress), &faulting);
	GetModuleHandleExA(flags, reinterpret_cast<LPCSTR>(&EndOnOwnCrash), &ours);
	if (faulting && faulting == ours) TerminateProcess(GetCurrentProcess(), kLabCrashExit);
	return EXCEPTION_CONTINUE_SEARCH;
}

void NoErrorDialogs() {
	SetErrorMode(SetErrorMode(0) | SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
	AddVectoredExceptionHandler(0, EndOnOwnCrash);
}

double MsSince(std::chrono::steady_clock::time_point start) {
	return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

constexpr unsigned kHitchLinesAtMost = 200;
constexpr auto kShotWait = std::chrono::seconds(8);

} // namespace

SyncTestLab* SyncTestLab::Install(const LabOptions& options, netplay::LogSink log, TakeLabBattle takeLabBattle,
                                  MatchStarted matchStarted, std::filesystem::path dataDir, std::string* why) {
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
	NoErrorDialogs();
	std::unique_ptr<SyncTestLab> lab(new SyncTestLab(options, std::move(log), takeLabBattle, std::move(dataDir), *addresses));
	if (!lab->Hook(matchStarted, why)) {
		netplay::Logf(lab->log_, "lab: not hooked: %s", why->c_str());
		return nullptr;
	}
	return lab.release();
}

bool InstallSyncTestLab(const LabOptions& options, netplay::LogSink log, TakeLabBattle takeLabBattle, MatchStarted matchStarted,
                        std::filesystem::path dataDir, std::string* why) {
	return SyncTestLab::Install(options, std::move(log), takeLabBattle, matchStarted, std::move(dataDir), why) != nullptr;
}

SyncTestLab::SyncTestLab(const LabOptions& options, netplay::LogSink log, TakeLabBattle takeLabBattle,
                         std::filesystem::path dataDir, const game::BattleAddresses& addresses)
	: options_(options), log_(std::move(log)), takeLabBattle_(takeLabBattle), dataDir_(std::move(dataDir)), addresses_(&addresses) {}

// The composition, in the order of EMBER_ROLLBACK_INGAME.md section 0: every hook collected, verified and committed in one
// transaction, then the battle's objects over them.
bool SyncTestLab::Hook(MatchStarted matchStarted, std::string* why) {
	const game::BattleAddresses& a = *addresses_;
	game::InstallBattleDriver(hooks_, a);
	pads_.InstallInto(hooks_, a);
	sound_.InstallInto(hooks_, a);
	hud_.InstallInto(hooks_, a);
	effects_.InstallInto(hooks_, a);
	const bool camera = patches_.InstallInto(hooks_, a);
	patches_.SetMatchStarted(matchStarted);
	effectTrace_.emplace(log_, options_.trace).InstallInto(hooks_, a);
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
	probe_.emplace(*game_, effects_, clock_, log_, options_.x1);
	probe_->SetEffectTrace(&*effectTrace_);
	if (options_.frameRecord) {
		record_.emplace(*game_, dataDir_, options_.frameRecord, options_.frameDumps, log_);
		probe_->SetRecord(&*record_);
	}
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
	if (system != system_) return;
	End("its System is gone");
	// Every Vfx object and stage actor died with the System: an effect still on the manager's live list (EffectState.hxx) is
	// one no battle owns any more, which the next battle inherits.
	const auto* manager = static_cast<const std::uint8_t*>(game::Resolve(addresses_->effects.manager.va, game::MainImage()));
	std::uint32_t live = 0;
	std::memcpy(&live, manager + game::eva::kLiveList + offsetof(game::eva::ListHeader, count), sizeof live);
	netplay::Logf(log_, "effects: after battle %u's System is gone, %u effects are live (the next battle inherits them)", battles_, live);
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
	control_[0] = control_[1] = 0xFFFFFFFFu;
	WatchControl();
	if (record_) {
		char header[160];
		std::snprintf(header, sizeof header, "battle %u, synctest depth %d, bot %s seed %u, battle seed %08x", battles_,
		              options_.distance, Name(options_.bot), options_.botSeed, options_.battleSeed);
		record_->Begin(battles_, header);
	}
	// Depth 0 is the reference run: every frame played and saved, none restored.
	tester_.emplace(*probe_, netplay::SyncTester::Config{options_.distance, options_.scheduleSeed, options_.mispredict, 1, false});
	if (tester_->FirstMismatch().verdict != netplay::SyncTester::Verdict::Clean) return Mismatch();
	netplay::Logf(log_, "lab: battle %u bound (System %p): %s", battles_, system, options_.distance ? "synctest" : "reference run");
}

void SyncTestLab::End(const char* why) {
	if (!system_) return;
	netplay::Logf(log_, "lab: battle %u ends (%s)", battles_, why);
	Summary();
	tester_.reset();
	bot_.reset();
	if (record_) record_->End();
	system_ = nullptr;
	game_->Unbind();
}

// The battle so far: at its end, and once its result is final (the match is decided; the lab run may stop there).
void SyncTestLab::Summary() {
	netplay::Logf(log_, "lab: battle %u: %d frames, %d of them fight frames; %u mismatches so far, %u hitches", battles_, frame_,
	              fightFrames_, mismatches_, hitches_);
	const netplay::SyncTester::Stats& st = tester_->Statistics();
	netplay::Logf(log_, "lab: synctest checks %d, frames compared %llu, deepest %d", st.checks, static_cast<unsigned long long>(st.compared),
	              st.deepest);
	for (std::size_t depth = 1; depth < st.checksAt.size(); ++depth) {
		if (st.checksAt[depth])
			netplay::Logf(log_, "lab: depth %zu: %d checks, %zu frames replayed", depth, st.checksAt[depth],
			              depth * static_cast<std::size_t>(st.checksAt[depth]));
	}
	netplay::Logf(log_, "%s", clock_.BattleLine().c_str());
	netplay::Logf(log_, "%s", probe_->OwnersLine().c_str());
}

int SyncTestLab::Frame() {
	if (options_.Shoots(frame_)) WaitForShot();
	if (frame_ == options_.crashAt) {
		netplay::Logf(log_, "lab: a deliberate crash before frame %d (SFXT_LAB_CRASH)", frame_);
		volatile std::uintptr_t nowhere = 0x10;
		*reinterpret_cast<volatile int*>(nowhere) = 0;
	}
	const auto start = std::chrono::steady_clock::now();
	const std::int32_t clockBefore = View().SpawnClock();
	const std::array<std::uint16_t, LabBot::kSlots> pads = bot_->Next();
	netplay::FrameInputs inputs{};
	for (std::size_t slot = 0; slot < pads.size(); ++slot) inputs.machine[slot].pad[0] = pads[slot];
	const bool fight = !probe_->InputsIgnored();
	if (!tester_->Step(inputs)) {
		const int result = game_->LastUpdateResult();
		Mismatch();
		return result;
	}
	++frame_;
	fightFrames_ += fight ? 1 : 0;
	probe_->AfterFrame();
	if (!resultTaken_ && game_->TakeConfirmedResult(frame_ - 1)) {
		resultTaken_ = true;
		Summary();
	}
	const int result = game_->LastUpdateResult();
	AfterFrame(clockBefore, MsSince(start));
	return result;
}

void SyncTestLab::AfterFrame(std::int32_t clockBefore, double ms) {
	const std::int32_t clockAfter = View().SpawnClock();
	if (options_.x1) netplay::Logf(log_, "x1: clock %d before %d after %d", frame_ - 1, clockBefore, clockAfter);
	WatchClock(clockBefore, clockAfter);
	WatchControl();
	WatchRequest();
	probe_->LogEffectsTrace(frame_ - 1);
	if (options_.vfxLines || options_.x1) {
		const game::VfxCensus census = game::CountVfx(View(), 0);
		if (options_.vfxLines && census.listed >= vfxListed_ + 3)
			netplay::Logf(log_, "vfx: frame %d listed %d (+%d)", frame_ - 1, census.listed, census.listed - vfxListed_);
		vfxListed_ = census.listed;
		for (std::size_t i = 0; i < census.classCount; ++i) {
			const std::uintptr_t vtable = census.classes[i];
			if (std::find(vfxClasses_.begin(), vfxClasses_.end(), vtable) != vfxClasses_.end()) continue;
			vfxClasses_.push_back(vtable);
			const std::uintptr_t va = vtable - reinterpret_cast<std::uintptr_t>(game::MainImage()) + game::kPreferredBase;
			netplay::Logf(log_, "vfx: an object of vftable %08X listed at frame %d (%s)", static_cast<unsigned>(va), frame_ - 1,
			              va == addresses_->objects.vfxActor.va ? "Vfx::Impl::Actor" : "another class: BattleEffects hooks only Actor's slot 15");
		}
	}
	if (nextDiscovery_ < options_.discoverAt.size() && fightFrames_ >= options_.discoverAt[nextDiscovery_]) {
		++nextDiscovery_;
		Discover();
	}
	if (ms > options_.hitchMs && hitches_++ < kHitchLinesAtMost)
		netplay::Logf(log_, "hitch: frame %d %.2f ms (%s)", frame_ - 1, ms, clock_.Parts().c_str());
	if (clock_.Frame(ms)) {
		netplay::Logf(log_, "%s at frame %d", clock_.WindowLine().c_str(), frame_);
		netplay::Logf(log_, "%s", probe_->EffectsLine(frame_).c_str());
	}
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
}

// X8: System +0x54 words [8] and [9] (1 and 1 when an update runs one substep), at the bind and whenever they change.
void SyncTestLab::WatchControl() {
	const game::BattleSystem s = View();
	const std::uint32_t w8 = s.ControlWord(8), w9 = s.ControlWord(9);
	if (w8 == control_[0] && w9 == control_[1]) return;
	control_[0] = w8;
	control_[1] = w9;
	netplay::Logf(log_, "x8: control [8] %u [9] %u at frame %d", w8, w9, frame_);
}

// The scene machine's request (Battle::Flow, System +0x24, +0x74; FlowState saves and restores it): its bytes whenever
// they change, with the printable ones, to read the string's layout off the game.
void SyncTestLab::WatchRequest() {
	const std::uint8_t* machine = View().FlowMachine();
	if (!machine || std::memcmp(machine + 0x74, request_.data(), request_.size()) == 0) return;
	std::memcpy(request_.data(), machine + 0x74, request_.size());
	char hex[3 * 0x1C + 1] = {}, text[0x1C + 1] = {};
	for (std::size_t i = 0; i < request_.size(); ++i) {
		std::snprintf(hex + 3 * i, 4, "%02x ", request_[i]);
		text[i] = request_[i] >= 0x20 && request_[i] < 0x7F ? static_cast<char>(request_[i]) : '.';
	}
	netplay::Logf(log_, "flow: request at frame %d: %s|%s|", frame_, hex, text);
}

void SyncTestLab::Discover() {
	const Discovery d = DiscoverChangingWords(View());
	netplay::Logf(log_, "coverage: discovery at fight frame %d (frame %d): %zu classes, %d unknown rings, %d unreadable", fightFrames_,
	              frame_, d.classes.size(), d.unknownRings, d.unreadable);
	for (const ClassDiscovery& c : d.classes) {
		for (const std::string& line : Describe(c)) netplay::Logf(log_, "%s", line.c_str());
	}
}

void SyncTestLab::Mismatch() {
	++mismatches_;
	const netplay::SyncTester::Report& r = tester_->FirstMismatch();
	netplay::Logf(log_, "lab: MISMATCH (%s) at frame %d, depth %d, %d fight frames in: %s", Describe(r.verdict), r.frame, r.depth,
	              fightFrames_, r.detail.c_str());
	if (options_.keepBytes && r.verdict != netplay::SyncTester::Verdict::GameFailure) {
		const std::vector<battle::ImagePart> first = game_->Images().Parts(netplay::SyncTester::kSavedTag);
		const std::vector<battle::ImagePart> other = game_->Images().Parts(netplay::SyncTester::kReplayedTag);
		netplay::Logf(log_, "lab: bytes: %s", DescribeByteDifferences(first, other).c_str());
		for (const auto& [parts, label] : {std::pair{&first, "first"}, std::pair{&other, "replayed"}}) {
			const std::filesystem::path path = dataDir_ / ("state-" + std::to_string(r.frame) + "-" + label + ".txt");
			const bool written = WriteTextFile(path, FormatStateDump(r.frame, label, *parts));
			netplay::Logf(log_, "lab: state dump %s %s", path.filename().string().c_str(), written ? "written" : "NOT written");
		}
	}
	End("a mismatch: the rest of the battle runs the game's own update");
}

// SFXT_LAB_SHOTS: the run script grabs the window while the lab waits before this frame (the screen shows the frame
// before it). The handshake is a file the lab writes and the script deletes.
void SyncTestLab::WaitForShot() {
	const std::filesystem::path request = dataDir_ / "shot-request.txt";
	if (!WriteTextFile(request, std::to_string(frame_) + "\n")) return;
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
