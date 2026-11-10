#include "LobbyHooks.hxx"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <utility>

namespace sfxt::lobby {
namespace {

std::string Seconds(uint32_t ms) {
	char text[24];
	std::snprintf(text, sizeof text, "%.1f s", ms / 1000.0);
	return text;
}

// The game launches the invitation entry: the root's `Invitation` (Game Launch Invitation; any state, the root's own).
bool IsInvitationLaunch(std::string_view kind, std::string_view message) { return kind == "Launch" && message == kLaunchMessage; }

} // namespace

Entry EntryOf(const char* env) { return env && std::string_view(env) == "flow" ? Entry::Walk : Entry::Hooks; }

const char* EntryName(Entry entry) { return entry == Entry::Walk ? "flow" : "hooks"; }

const char* CallName(Call call) {
	switch (call) {
	case Call::None: return "none";
	case Call::Create: return "create";
	case Call::Launch: return "launch";
	case Call::Invite: return "invite";
	case Call::Fallback: return "fallback";
	case Call::GiveUp: return "give up";
	}
	return "?";
}

const char* PhaseName(Direct::Phase phase) {
	switch (phase) {
	case Direct::Phase::Off: return "off";
	case Direct::Phase::WaitMenu: return "waiting for the main menu";
	case Direct::Phase::Creating: return "creating";
	case Direct::Phase::Created: return "created";
	case Direct::Phase::Launching: return "launching";
	case Direct::Phase::Entering: return "entering";
	case Direct::Phase::WaitHost: return "waiting for the host's lobby";
	case Direct::Phase::Inviting: return "inviting";
	case Direct::Phase::Invited: return "invited";
	case Direct::Phase::Joining: return "joining";
	case Direct::Phase::Failed: return "failed";
	}
	return "?";
}

void Direct::Start(Role role, uint32_t now) {
	*this = Direct{};
	role_ = role;
	startedAt_ = now;
	Go(role == Role::Host ? Phase::WaitMenu : Phase::WaitHost, now,
	   role == Role::Host ? "lobby: hooks: host: create the Endless session once the main menu takes input"
	                      : "lobby: hooks: guest: the room host's invite once its lobby is open");
}

void Direct::Stop() {
	phase_ = Phase::Off;
	pending_ = Call::None;
}

void Direct::Go(Phase phase, uint32_t now, std::string note) {
	phase_ = phase;
	at_ = now;
	if (!note.empty()) notes_.push_back(std::move(note));
}

Call Direct::Fail(Call how, std::string why, uint32_t now) {
	why_ = std::move(why);
	Go(Phase::Failed, now, std::string("lobby: hooks: ") + (how == Call::Fallback ? "fallback at " : "gave up at ") + PhaseName(phase_) + ": " + why_);
	return how;
}

void Direct::CallFailed(Call call, std::string why, uint32_t now) {
	(void)now;
	if (phase_ == Phase::Off || phase_ == Phase::Failed || pending_ != Call::None) return;
	// Until the launch is taken the main menu is still up and FLOW can walk from it; past it the scene is the root's.
	pending_ = phase_ == Phase::Entering || phase_ == Phase::Joining ? Call::GiveUp : Call::Fallback;
	why_ = std::string(CallName(call)) + ": " + why;
}

void Direct::OnInvite(int answer, uint32_t now) {
	if (phase_ != Phase::Inviting) return;
	asking_ = false;
	switch (answer) {
	case kInvitePosted:
		Go(Phase::Invited, now, "lobby: hooks: guest: xlive posted the room host's invite (" + Seconds(now - startedAt_) + " after the seat)");
		break;
	case kInviteNotYet:
		if (!waitNoted_) notes_.push_back("lobby: hooks: guest: xlive has no session of the room host yet: asking again");
		waitNoted_ = true;
		break;
	case kInviteMissing: pending_ = Call::Fallback, why_ = "this xlive.dll has no EmberNet_AcceptRoomInvite"; break;
	default: pending_ = Call::Fallback, why_ = "xlive cannot invite here (no seat, or this is the room host)"; break;
	}
}

Call Direct::Frame(const GameView& view, bool hostLobbyOpen, uint32_t now) {
	if (phase_ == Phase::Off || phase_ == Phase::Failed) return Call::None;
	if (pending_ != Call::None) {
		const Call how = std::exchange(pending_, Call::None);
		return Fail(how, why_, now);
	}
	if (view.sessionState != lastState_) {
		if (role_ == Role::Host && phase_ != Phase::WaitMenu)
			notes_.push_back("lobby: hooks: host: session state " + std::to_string(lastState_) + " -> " + std::to_string(view.sessionState));
		lastState_ = view.sessionState;
	}
	switch (phase_) {
	case Phase::WaitMenu:
		if (!view.mainMenuReady) return Call::None;
		if (!menuSeen_) menuSeen_ = true, menuAt_ = now;
		if (!view.rootKnown || !view.sessionSystem) {
			if (now - menuAt_ <= kObjectsMs) return Call::None;
			return Fail(Call::Fallback, !view.rootKnown ? "the game's root (ProdGameRoot) is not known" : "the session system is not the expected one", now);
		}
		// Busy: another session or partner operation (the game's own may take ~12 s, a stats read); not for ever.
		if (view.busy) {
			if (!busySeen_) busySeen_ = true, busyAt_ = now;
			if (now - busyAt_ <= kCreateMs) return Call::None;
			return Fail(Call::Fallback, "the session stayed busy for " + Seconds(kCreateMs), now);
		}
		busySeen_ = false;
		// The session creates only from its reset state 0 (C 0x7B17B0); in 2 it is a lobby session already (the menu's
		// poll would Transit on to EndlessBattle with it), so the launch goes.
		if (view.sessionState == 2) {
			Go(Phase::Created, now, "lobby: hooks: host: the session is in the lobby state (2) already: no create");
			return Call::None;
		}
		if (view.sessionState != 0) {
			if (now - menuAt_ <= kObjectsMs) return Call::None;
			return Fail(Call::Fallback, "the session is in state " + std::to_string(view.sessionState) + ", not 0: no create", now);
		}
		Go(Phase::Creating, now, "lobby: hooks: host: Create Endless (Game_XLive vf2, the menu's criteria)");
		return Call::Create;
	case Phase::Creating:
		if (view.sessionState == 2 && !view.busy) {
			Go(Phase::Created, now, "lobby: hooks: host: the session is in the lobby state (2) after " + Seconds(now - at_));
			return Call::None;
		}
		if (now - at_ <= kCreateMs) return Call::None;
		if (view.busy) return Fail(Call::GiveUp, "the create still runs after " + Seconds(kCreateMs), now);
		return Fail(Call::Fallback, "the session did not reach state 2 in " + Seconds(kCreateMs) + " (state " + std::to_string(view.sessionState) + ")", now);
	case Phase::Created:
		if (!view.rootKnown) return Fail(Call::Fallback, "the game's root is gone", now);
		// A box shown now is closed by the launch itself, in the same frame, as App_InviteAccepted (C 0xB36320) closes
		// it: alone, its waiters would carry on (LOBBY_HOOKS §5); torn down with the scene, none does.
		Go(Phase::Launching, now, std::string("lobby: hooks: host: root launch Invitation (on to EB_Lobby)") +
		                              (view.dialogShown ? ", the shown box closed with it as the game's invite handler does" : ""));
		return Call::Launch;
	case Phase::Launching:
		// The launch looks its row up inside its own call (C 0xBA7C50 -> 0xAF5FB0 -> 0xBD2900): none seen means the root has
		// aborted the main menu all the same, so no walk from here.
		if (now - at_ > kLaunchRowMs) return Fail(Call::GiveUp, "the root launch brought no Invitation row in " + Seconds(kLaunchRowMs), now);
		return Call::None;
	case Phase::Entering:
		if (now - at_ > kEnterMs) return Fail(Call::GiveUp, "no EndlessBattle Launch Init " + Seconds(kEnterMs) + " after the launch", now);
		return Call::None;
	case Phase::WaitHost:
		if (!view.mainMenuReady) return Call::None;
		if (!menuSeen_) menuSeen_ = true, menuAt_ = now;
		if (!hostLobbyOpen) {
			// As FLOW's guest waits in ONLINE BATTLE (kGuestMenuMs): an older host never says it (I8, mixed builds).
			if (!waitNoted_) notes_.push_back("lobby: hooks: guest: waiting for the room host's lobby");
			waitNoted_ = true;
			if (now - menuAt_ > kGuestMenuMs) return Fail(Call::GiveUp, "the room host's lobby did not open in " + Seconds(kGuestMenuMs), now);
			return Call::None;
		}
		waitNoted_ = false;
		Go(Phase::Inviting, now, "lobby: hooks: guest: the room host's lobby is open: accepting its invite");
		firstAskAt_ = now;
		[[fallthrough]];
	case Phase::Inviting:
		if (asking_) return Call::None;
		if (now - firstAskAt_ > kInviteMs) return Fail(Call::Fallback, "xlive had no session of the room host in " + Seconds(kInviteMs), now);
		if (asked_ && now - askedAt_ < kInviteRetryMs) return Call::None;
		asked_ = true;
		askedAt_ = now;
		asking_ = true;
		return Call::Invite;
	case Phase::Invited:
		if (now - at_ > kInviteTakenMs) return Fail(Call::Fallback, "the game did not launch the invitation in " + Seconds(kInviteTakenMs), now);
		return Call::None;
	case Phase::Joining:
		if (now - at_ > kJoinMs) return Fail(Call::GiveUp, "the invitation reached no lobby in " + Seconds(kJoinMs), now);
		return Call::None;
	default: return Call::None;
	}
}

const Row* Direct::OnFlowRow(std::string_view state, std::string_view kind, std::string_view message, uint32_t now) {
	if (phase_ == Phase::Launching && IsInvitationLaunch(kind, message)) {
		Go(Phase::Entering, now, std::string("lobby: hooks: host: ") + std::string(state) + " Launch Invitation takes Invitation Transit EndlessBattle's row");
		return &kEndlessEntry;
	}
	if (phase_ == Phase::Entering && IsInvitationLaunch(kind, message)) return &kEndlessEntry; // a screen may ask again
	if (phase_ == Phase::Invited && IsInvitationLaunch(kind, message)) {
		Go(Phase::Joining, now, "lobby: hooks: guest: the game took the invite (" + std::string(state) + " Launch Invitation)");
		return nullptr;
	}
	// The invitation failed (its dialog, then MainMenuBackToTop, C 0xAE5130): back at the main menu, FLOW can walk.
	if (phase_ == Phase::Joining && state == "Invitation" && kind == "Transit" && message == "MainMenuBackToTop") {
		pending_ = Call::Fallback;
		why_ = "the invitation went back to the main menu";
	}
	return nullptr;
}

std::vector<std::string> Direct::TakeNotes() { return std::exchange(notes_, {}); }

CreateSettings CreateSettingsOf(const uint8_t (&raw)[kCreateSettingsSize], int chara) {
	CreateSettings s;
	for (int i = 0; i < 7; ++i) s.w[i] = static_cast<uint16_t>(raw[2 * i] | raw[2 * i + 1] << 8);
	s.e = raw[0x0E];
	s.f = raw[0x0F];
	s.chara = chara;
	s.range = static_cast<uint16_t>(raw[0x30] | raw[0x31] << 8);
	return s;
}

std::array<uint32_t, kCriteriaDwords> EndlessCriteria(const CreateSettings& s, bool partnered) {
	// C 0xA864D0 (the jump tables at 0xA865A5, 0xA865CB, 0xA8664F, 0xA8666A as decompiled), dword by dword.
	auto choice = [](uint16_t w, uint32_t other) -> uint32_t { return w >= 1 && w <= 3 ? w - 1u : other; };
	const uint32_t r = s.range;
	std::array<uint32_t, kCriteriaDwords> c{};
	c[0] = 0;                          // not ranked
	c[1] = 1;                          // Endless
	c[2] = choice(s.w[2], 3);
	c[3] = choice(s.w[1], 4);
	c[4] = s.w[3] != 1;
	c[5] = 0;
	c[6] = 1;
	c[7] = r <= 3 ? 1 : r == 4 ? 0 : 2;
	c[8] = r <= 2 ? 1 : r <= 4 ? 0 : 2;
	c[9] = r <= 1 ? 1 : r <= 4 ? 0 : 2;
	c[10] = r == 0 ? 1 : r <= 4 ? 0 : 2;
	c[11] = 0;
	c[12] = 1;
	c[13] = 0;
	c[14] = s.w[6] != 0;
	c[15] = s.w[5];
	c[16] = s.f;
	c[17] = s.e;
	c[18] = static_cast<uint32_t>(s.chara);
	c[19] = static_cast<uint32_t>(s.w[0]) - (s.w[6] == 0 ? 1u : 0u); // max members (0xA86690..0xA8669C)
	c[20] = s.w[4] + (partnered ? 1u : 0u);                           // private slots (edx into 0xA827E0)
	return c;
}

std::string DescribeCriteria(const uint32_t (&c)[kCriteriaDwords]) {
	std::string text;
	char part[64];
	for (size_t i = 0; i < kCriteriaDwords; ++i) {
		std::snprintf(part, sizeof part, "%s%08x", i ? " " : "", c[i]);
		text += part;
	}
	// The names are what the session create (C 0x7B0F30) does with each dword: an XUserSetContext id, a property.
	std::snprintf(part, sizeof part, " | ranked %d mode %d", static_cast<int>(c[0]), static_cast<int>(c[1]));
	text += part;
	std::snprintf(part, sizeof part, " ctx3 %d ctx4 %d ctx5 %d ctx6 %d ctx12 %d", static_cast<int>(c[2]), static_cast<int>(c[3]),
	              static_cast<int>(c[4]), static_cast<int>(c[5]), static_cast<int>(c[6]));
	text += part;
	std::snprintf(part, sizeof part, " rank ctx13-16 %d,%d,%d,%d", static_cast<int>(c[7]), static_cast<int>(c[8]), static_cast<int>(c[9]),
	              static_cast<int>(c[10]));
	text += part;
	std::snprintf(part, sizeof part, " ctx8 %d [12] %d prop19 %d ctx10 %d", static_cast<int>(c[11]), static_cast<int>(c[12]),
	              static_cast<int>(c[13]), static_cast<int>(c[14]));
	text += part;
	std::snprintf(part, sizeof part, " prop3 %d,%d,%d,%d", static_cast<int>(c[15]), static_cast<int>(c[16]), static_cast<int>(c[17]),
	              static_cast<int>(c[18]));
	text += part;
	std::snprintf(part, sizeof part, " max %d private %d", static_cast<int>(c[19]), static_cast<int>(c[20]));
	return text + part;
}

std::string ApplyTestRules(std::array<uint32_t, kCriteriaDwords>& c, const char* rounds, const char* timer) {
	// The value the game has at or above n, as its criteria dword: index i of `values`, the last one past them.
	auto pick = [](const char* text, std::initializer_list<int> values, int& chosen) -> int {
		if (!text || !*text) return -1;
		char* end = nullptr;
		const long n = std::strtol(text, &end, 10);
		if (*end || n <= 0) return -2;
		int i = 0;
		for (int v : values) {
			chosen = v;
			if (n <= v) break;
			++i;
		}
		return std::min<int>(i, static_cast<int>(values.size()) - 1);
	};
	if ((!rounds || !*rounds) && (!timer || !*timer)) return {};
	std::string line = "lobby: test rules (SFXT_TEST_ROUNDS/SFXT_TEST_TIMER):";
	int value = 0;
	char part[96];
	if (const int i = pick(rounds, {1, 3, 5, 7}, value); i >= 0) {
		std::snprintf(part, sizeof part, " rounds %d ([3] ctx4 %u -> %d)", value, c[3], i);
		c[3] = static_cast<uint32_t>(i);
		line += part;
	} else if (i == -2) {
		line += " rounds '" + std::string(rounds) + "' is not a positive number (the save's kept)";
	}
	if (const int i = pick(timer, {30, 60, 99}, value); i >= 0) {
		std::snprintf(part, sizeof part, " timer %d s ([2] ctx3 %u -> %d)", value, c[2], i);
		c[2] = static_cast<uint32_t>(i);
		line += part;
	} else if (i == -2) {
		line += " timer '" + std::string(timer) + "' is not a positive number (the save's kept)";
	}
	return line;
}
} // namespace sfxt::lobby
