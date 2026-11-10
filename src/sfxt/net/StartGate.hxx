// The online battle's first GGPO frame, on every fighting machine at once (SKEW, from the M3 two-PC run 2026-11-09).
//
// Each machine runs the intro locally and steps GGPO from its own FIGHT, which comes at its own wall time: the battles
// load at different speeds and the sessions synchronise at different times. A machine that steps first ran into the
// prediction limit eight frames on, held there until the other's inputs came, and was left ~3 frames ahead
// ("timesync, 3 frames ahead at frame 23"), which the pacer repays slowly after a stall: early 6-deep rollbacks
// against a bound of 5 at (50,10,1) delay 2, and 20 held frames.
//
// The gate: a fighter steps its first frame (its first input goes out), then holds the next one until
//   (a) every remote fighter's first input has arrived here (NetSession::FirstInputsIn), and
//   (b) one one-way trip (half the worst round trip to a live remote fighter) has passed since its own first frame.
// The last machine to step its first frame M (at tM) has the others' first inputs already, so it waits (b), until
// tM + L. Every other machine gets M's first input at tM + L (a), later than its own (b). Both open at tM + L: the
// second frame starts on every member within the poll's granularity (one update) and the links' asymmetry, so the
// battle starts with no rift. Machines that step their first frame within L of each other open at the later one's
// tM + L the same way. A first input lost on the way arrives with the sender's next frame (its pending output still
// holds the unacked first one) or with GGPO's resend after at most 200 ms, whichever comes first, which leaves the
// machine that waited for it about one one-way trip and a frame behind; the pacer repays it as any other rift.
//
// The wait is not a prediction stall and is not counted as held: no input is refused, and the frames it takes come
// before the battle's first 120 (TEST_PLAN §4.3). A spectator does not gate: it plays what its host confirmed.
// After kTimeoutMs the gate opens anyway (a member still loading); GGPO's prediction limit and disconnect timeout take
// it from there, as before.
// Header-only, no Windows, GGPO or game includes; the sidecar's NetplayFrame and the in-process GGPO test
// (SfxtNetSessionStartSkew*) run it through the same call, NetSession::StartGateHolds.
#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>

namespace sfxt::net {

class StartGate {
public:
	enum class Why : uint8_t { Closed, Aligned, TimedOut };
	static constexpr uint32_t kTimeoutMs = 5000;
	// A round trip past this is a stall (a loading screen), not a route: the wait is capped at half of it.
	static constexpr int kMaxPingMs = 1000;

	// A new session: the next stepped frame is its first.
	void Reset() { *this = StartGate{}; }

	// After every frame this machine stepped (nowMs: a steady millisecond clock (GetTickCount's 16 ms steps are a whole
	// frame), GateNowMs below). The first one starts the wait.
	void OnStepped(uint32_t nowMs) {
		if (stepped_) return;
		stepped_ = true;
		firstAtMs_ = nowMs;
	}

	// Before each frame: may it be stepped? Always before the first frame and once open. inputsIn: every live remote
	// fighter's first input has arrived (NetSession::FirstInputsIn); worstPingMs: the largest round trip to a live remote
	// fighter (0 or less: unknown, then only the inputs are waited for). A false is one frame held by the gate.
	bool MayStep(uint32_t nowMs, bool inputsIn, int worstPingMs) {
		if (!stepped_ || why_ != Why::Closed) return true;
		const uint32_t waited = nowMs - firstAtMs_;
		if (inputsIn && waited >= OneWayMs(worstPingMs)) why_ = Why::Aligned;
		else if (waited >= kTimeoutMs) why_ = Why::TimedOut;
		if (why_ != Why::Closed) {
			openedAfterMs_ = waited;
			oneWayMs_ = OneWayMs(worstPingMs);
			return true;
		}
		++held_;
		return false;
	}

	// Half the round trip, the wait after this machine's own first frame; 0 when no round trip is known.
	static constexpr uint32_t OneWayMs(int pingMs) { return pingMs <= 0 ? 0u : static_cast<uint32_t>((std::min)(pingMs, kMaxPingMs) / 2); }

	bool Stepped() const { return stepped_; }
	bool Open() const { return why_ != Why::Closed; }
	Why Opened() const { return why_; }
	int Held() const { return held_; }                    // frames the gate held
	uint32_t OpenedAfterMs() const { return openedAfterMs_; } // from the first frame to the open
	uint32_t OneWayMsAtOpen() const { return oneWayMs_; }

private:
	bool stepped_ = false;
	Why why_ = Why::Closed;
	uint32_t firstAtMs_ = 0, openedAfterMs_ = 0, oneWayMs_ = 0;
	int held_ = 0;
};

// The gate's clock: milliseconds since its first call, steady (GetTickCount's 16 ms steps are a whole frame).
inline uint32_t GateNowMs() {
	static const auto start = std::chrono::steady_clock::now();
	return static_cast<uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count());
}

} // namespace sfxt::net
