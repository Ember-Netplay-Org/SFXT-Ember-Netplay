// A developer's private room with no hands on the copy (DevRoom.hxx).
#include "ember/DevRoom.hxx"

#include "battle/NetplayBattle.hxx"
#include "ember/DevLoopback.hxx"
#include "ember/DevPublicRoom.hxx"
#include "ember/DevRoomRoles.hxx"
#include "ember/DevStepTimer.hxx"
#include "ember/DevMesh.hxx"
#include "ember/DevReplay.hxx"
#include "ember/DevTraining.hxx"
#include "ember/RoomBattle.hxx"
#include "ember/RoomLaunch.hxx"

#include "ember/SfxtCostumes.hxx"
#include "ember/SfxtLook.hxx"
#include "ember/SfxtPickStore.hxx"
#include "ember/SfxtShell.hxx"
#include "ember/SfxtTraining.hxx"
#include "game/MenuFlow.hxx"
#include "sfxt/Sfxt.hxx"

#include "netplay/OwnService.hxx"
#include "session/RoomQueries.hxx"
#include "sf4e/sf4e__NetplayFacade.hxx"

#include <windows.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace sfxte {

namespace {

namespace facade = sf4e::NetplayFacade;
namespace commands = sf4e::commands;
using Snapshot = facade::RuntimeSnapshot;
using sf4e::netplay::MatchState;
using sf4e::netplay::RoomState;
using devroom::Door;
using devroom::Role;
using devroom::SeatRule;

enum class Stage { Setup, Join, Opening, Busy, Seat, Play, Departing, Done, Stopped };

// SFXT_DEV_LEAVE: this copy leaves the room `seconds` after its seat, or that long into its first match; or, as the
// host, kicks the other member or closes the room that long after its seat; or quits the game (Quit: ExitProcess on a
// thread of its own, the way a game quitting off its game thread ends; EmberHost leaves the room on the game thread).
struct Leave {
	enum class From { Seat, FirstMatch } from = From::FirstMatch;
	enum class How { Leave, Kick, Close, Quit } how = How::Leave;
	int seconds = 0;
};

// SFXT_DEV_REMATCH: what this copy does over a held WIN (Plan::overTheWin).
enum class OverTheWin { SavedRules, Rematch, AnswerNothing };

// What the switches ask, read once.
struct Plan {
	explicit Plan(const Role& named) : role(named) {}
	Role role; // SFXT_DEV_ROOM's word's row (DevRoomRoles.hxx)
	// SFXT_DEV_TRUST=1 (and every role through the service): the Ember ID made and the own service trusted before the
	// room, as a player who reports private rooms' games to it has them.
	bool trust = false;
	int matches = 1;
	// SFXT_DEV_ROOM's third number: the seat this copy takes at table 0 (the library's TableSeats) in place of its role's;
	// 2 and 3 are a room of pairs' partners.
	std::optional<int> seat;
	// SFXT_DEV_TEAMS=scramble|tag|duo-vs-solo|coop-training: the owner enables teams and sets the table's lineup.
	std::optional<sfxt::game::Lineup> pairPlay;
	sf4e::room::Teams Teams() const { return pairPlay ? sf4e::room::Teams::Pairs : sf4e::room::Teams::Singles; }
	std::wstring inviteFile;
	std::optional<int> fixedDelay = 2; // empty: the library's Auto (the delay from the measured ping)
	int rounds = 1, roundSeconds = 30;
	sf4e::room::RoomType type = sf4e::room::RoomType::Classic;
	std::optional<Leave> leave;
	// SFXT_DEV_TRAINING=room: seated and alone at the table, this copy waits in Training (the room's Wait in Training)
	// until its opponent sits down and the call brings it back. SFXT_DEV_SIT_WHEN=training: this copy takes its seat only
	// once another member is in Training (with `,<seconds>`, that long after it first saw them there).
	bool waitInTraining = false;
	bool sitWhenOtherTrains = false;
	int sitAfterSeconds = 0;
	// SFXT_DEV_RECOLOUR=<point>,<partner>: after the first match, the pick's two colours (looks::Colour) become these, so
	// the next Ready carries another seat payload (a rematch must launch with it, never go on with the last one's).
	std::optional<std::array<int, 2>> recolour;
	// SFXT_DEV_HOLD=<seconds>: the first Ready waits this long after the seat (time for SFXT_DEV_EDIT's editor visit
	// while the seat is free, and for the other copy to close the room on it).
	unsigned holdSeconds = 0;
	// SFXT_DEV_REMATCH=1 or 0: the host's table rules ask for the prompt over the WIN (Rules::instantRematch, which a
	// copy's saved table rules may have off), and over each held WIN this copy chooses Rematch (1) or answers nothing (0:
	// the prompt runs out, which gives the seat up, and the copy sits down and readies again in the room). Unset: the
	// saved table rules, and Rematch over any held WIN.
	OverTheWin overTheWin = OverTheWin::SavedRules;
	// SFXT_DEV_SET=<games>: the host's table plays sets of first to that many games, so its rotation seats the queue;
	// unset, the room's own default (no set length: the same pair stays seated).
	std::optional<sf4e::room::SetFormat> setFormat;
	// SFXT_DEV_WATCH=watch: the watcher chooses Watch before the start, then Join queue once the watched game is over;
	// unset or queue, it joins the queue at once (and watches the game it waits out).
	bool watchFirst = false;
};

// SFXT_DEV_LEAVE: `<seconds>` into the first match, `seat:<seconds>` after the seat, or for the room's owner
// `kick:<seconds>` and `close:<seconds>` after its seat; `quit:<seconds>` into the first match and `quit-seat:<seconds>`
// after the seat quit the game instead.
std::optional<Leave> ReadLeave(std::string_view text, const Role& role) {
	struct Word { std::string_view prefix; Leave::From from; Leave::How how; bool ownerOnly; };
	constexpr Word kWords[] = {{"seat:", Leave::From::Seat, Leave::How::Leave, false}, {"kick:", Leave::From::Seat, Leave::How::Kick, true},
		{"close:", Leave::From::Seat, Leave::How::Close, true}, {"quit-seat:", Leave::From::Seat, Leave::How::Quit, false},
		{"quit:", Leave::From::FirstMatch, Leave::How::Quit, false}, {"", Leave::From::FirstMatch, Leave::How::Leave, false}};
	for (const Word& word : kWords) {
		if (text.substr(0, word.prefix.size()) != word.prefix) continue;
		const std::string_view number = text.substr(word.prefix.size());
		int seconds = 0;
		const auto [end, error] = std::from_chars(number.data(), number.data() + number.size(), seconds);
		if (error != std::errc() || end != number.data() + number.size() || seconds < 0 || (word.ownerOnly && !role.owner)) return std::nullopt;
		return Leave{word.from, word.how, seconds};
	}
	return std::nullopt;
}

std::optional<Plan> ReadPlan() {
	const char* room = std::getenv("SFXT_DEV_ROOM");
	if (!room || !*room) return std::nullopt;
	char word[16] = {};
	int matches = 1, seat = -1;
	if (std::sscanf(room, "%15[a-z-],%d,%d", word, &matches, &seat) < 1 || matches < 1 || seat < -1 || seat > 3) {
		sfxt::Log("dev room: SFXT_DEV_ROOM=%s is not [public-]host|[public-]guest|watcher[,<matches>[,<seat 0-3>]]: off", room);
		return std::nullopt;
	}
	const Role* role = devroom::FindRole(word);
	if (!role) {
		sfxt::Log("dev room: SFXT_DEV_ROOM role \"%s\" is not host, guest, watcher, public-host or public-guest: off", word);
		return std::nullopt;
	}
	Plan plan(*role);
	plan.matches = matches;
	const char* trust = std::getenv("SFXT_DEV_TRUST");
	plan.trust = role->ThroughService() || (trust && std::strcmp(trust, "1") == 0);
	// The trust and public-room steps act on the own service for real: only a lab build made against a service on this PC.
	if (plan.trust && !IsLoopbackOrigin(sf4e::netplay::OwnServiceOrigin)) {
		sfxt::Log("dev room: refused: SFXT_DEV_ROOM=public-* and SFXT_DEV_TRUST act on the own service, %s, which is not on this "
			"PC; build the lab with -DEMBER_SERVICE=http://127.0.0.1:<port>: off", sf4e::netplay::OwnServiceOrigin);
		return std::nullopt;
	}
	if (seat >= 0 && !role->FixedSeat()) {
		sfxt::Log("dev room: SFXT_DEV_ROOM=%s names a seat for a role the room's rotation seats: off", room);
		return std::nullopt;
	}
	if (seat >= 0) plan.seat = seat;
	if (const char* teams = std::getenv("SFXT_DEV_TEAMS")) plan.pairPlay = sfxt::game::PairLineupOfWord(teams);
	wchar_t file[MAX_PATH] = {};
	const DWORD length = GetEnvironmentVariableW(L"SFXT_DEV_INVITE", file, MAX_PATH);
	if (!role->ThroughService() && (!length || length >= MAX_PATH)) {
		sfxt::Log("dev room: SFXT_DEV_INVITE names no file: off");
		return std::nullopt;
	}
	if (length && length < MAX_PATH) plan.inviteFile = file;
	if (const char* delay = std::getenv("SFXT_DEV_DELAY"))
		plan.fixedDelay = std::strcmp(delay, "auto") == 0 ? std::nullopt : std::optional<int>(std::atoi(delay));
	if (const char* rules = std::getenv("SFXT_DEV_RULES")) std::sscanf(rules, "%d/%d", &plan.rounds, &plan.roundSeconds);
	if (const char* type = std::getenv("SFXT_DEV_ROOM_TYPE")) {
		if (!std::strcmp(type, "arcade")) plan.type = sf4e::room::RoomType::Arcade;
		else if (!std::strcmp(type, "king")) plan.type = sf4e::room::RoomType::King;
		else if (std::strcmp(type, "classic")) sfxt::Log("dev room: SFXT_DEV_ROOM_TYPE=%s is not classic|arcade|king: Classic", type);
	}
	if (plan.pairPlay && role->ThroughService() && sf4e::room::PrivatePairPlay(PairPlayOf(*plan.pairPlay))) {
		sfxt::Log("dev room: refused: this team mode needs a private room");
		return std::nullopt;
	}
	const char* training = std::getenv("SFXT_DEV_TRAINING");
	plan.waitInTraining = training && std::strcmp(training, "room") == 0;
	if (const char* when = std::getenv("SFXT_DEV_SIT_WHEN"); when && std::strncmp(when, "training", 8) == 0) {
		plan.sitWhenOtherTrains = true;
		if (when[8] == ',') plan.sitAfterSeconds = std::atoi(when + 9);
	}
	if (const char* leave = std::getenv("SFXT_DEV_LEAVE"); leave && *leave) {
		plan.leave = ReadLeave(leave, *role);
		if (!plan.leave) sfxt::Log("dev room: SFXT_DEV_LEAVE=%s is not <s>, seat:<s>, quit:<s>, quit-seat:<s>, or (the room's owner) kick:<s> or close:<s>: the copy stays", leave);
	}
	if (const char* hold = std::getenv("SFXT_DEV_HOLD")) plan.holdSeconds = static_cast<unsigned>(std::strtoul(hold, nullptr, 10));
	if (const char* rematch = std::getenv("SFXT_DEV_REMATCH"); rematch && *rematch)
		plan.overTheWin = std::strcmp(rematch, "0") == 0 ? OverTheWin::AnswerNothing : OverTheWin::Rematch;
	if (const char* set = std::getenv("SFXT_DEV_SET"); set && sf4e::room::ValidGamesToWin(std::atoi(set)))
		plan.setFormat = static_cast<sf4e::room::SetFormat>(std::atoi(set));
	if (const char* watch = std::getenv("SFXT_DEV_WATCH")) plan.watchFirst = std::strcmp(watch, "watch") == 0;
	if (const char* recolour = std::getenv("SFXT_DEV_RECOLOUR"); recolour && *recolour) {
		std::array<int, 2> colours{};
		if (std::sscanf(recolour, "%d,%d", &colours[0], &colours[1]) == 2 && looks::ValidColour(colours[0]) && looks::ValidColour(colours[1]))
			plan.recolour = colours;
		else sfxt::Log("dev room: SFXT_DEV_RECOLOUR=%s is not <point colour>,<partner colour>: no change", recolour);
	}
	return plan;
}

std::string ReadLine(const std::wstring& path) {
	std::ifstream in(path);
	std::string line;
	std::getline(in, line);
	while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
	return line;
}

// Whole or not at all (a temp file and a rename), so the other copy never reads half a line.
bool WriteLine(const std::wstring& path, const std::string& line) {
	const std::wstring temp = path + L".tmp";
	{
		std::ofstream out(temp, std::ios::trunc);
		out << line << '\n';
		out.flush();
		if (!out) return false;
	}
	return MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
}

// An opening or a join that has not even begun after this long is asked for again, at most kOpenings times in all.
constexpr unsigned kOpeningRetrySeconds = 20;
constexpr int kOpenings = 3;

class DevRoom {
public:
	explicit DevRoom(Plan plan) : plan_(std::move(plan)) {
		sfxt::Log("dev room: %s%.*s at seat %d%s%s for %d match(es), delay %d, %d round(s) of %d s, room type %d%s%s%s",
		          plan_.trust && !plan_.role.ThroughService() ? "trusting " : "", static_cast<int>(plan_.role.word.size()), plan_.role.word.data(),
		          SeatIndex() + 1, plan_.pairPlay ? " of a room of pairs playing " : "", plan_.pairPlay ? sfxt::game::Name(*plan_.pairPlay) : "", plan_.matches, plan_.fixedDelay.value_or(-1), plan_.rounds,
		          plan_.roundSeconds, static_cast<int>(plan_.type),
		          !plan_.leave ? "" : plan_.leave->from == Leave::From::Seat ? ", leaving after its seat" : ", leaving during its first match",
		          plan_.waitInTraining ? ", waiting in Training until called" : "", plan_.sitWhenOtherTrains ? ", sitting once the other trains" : "");
		if (plan_.role.WritesInvitation()) DeleteFileW(plan_.inviteFile.c_str()); // a stale invitation from an earlier run
		Enter(Stage::Setup);
	}

	void Tick() {
		const std::shared_ptr<const Snapshot> now = facade::GetRuntimeSnapshotShared();
		switch (stage_) {
		case Stage::Setup: Setup(*now); break;
		case Stage::Join: Join(*now); break;
		case Stage::Opening: Opening(*now); break;
		case Stage::Busy: Busy(*now); break;
		case Stage::Seat: Seat(*now); break;
		case Stage::Play: Play(*now); break;
		case Stage::Departing: Depart(*now); break;
		case Stage::Done:
		case Stage::Stopped: break;
		}
	}

private:
	// The seat SFXT_DEV_ROOM names, else the role's own, else the one the room's rotation gave the watcher.
	int SeatIndex() const { return plan_.seat.value_or(plan_.role.FixedSeat().value_or(watcherSeat_)); }

	void Enter(Stage stage) {
		stage_ = stage;
		timer_.Restart();
	}
	void Stop(const char* step, const std::string& why) {
		sfxt::Log("dev room: stopped at %s: %s", step, why.c_str());
		Enter(Stage::Stopped);
	}

	sf4e::netplay::PlayerPreferences Preferences(const Snapshot& now) const {
		sf4e::netplay::PlayerPreferences preferences = now.preferences;
		preferences.autoInputDelay = !plan_.fixedDelay;
		if (plan_.fixedDelay) preferences.inputDelay = *plan_.fixedDelay;
		preferences.tableRules.roundCount = static_cast<std::uint8_t>(plan_.rounds);
		preferences.tableRules.roundTime = static_cast<std::uint16_t>(plan_.roundSeconds);
		// Select Teams before Team mode, as Create does. A private lineup is not
		// valid in the saved defaults of a singles room, even before it opens.
		if (plan_.role.owner) {
			preferences = sf4e::netplay::WithRoomTeams(std::move(preferences), plan_.Teams());
			if (plan_.pairPlay) preferences.tableRules.pairPlay = PairPlayOf(*plan_.pairPlay);
		}
		preferences.lobby.roundCount = plan_.rounds;
		preferences.lobby.roundTime = plan_.roundSeconds;
		if (plan_.setFormat) preferences.tableRules.format = *plan_.setFormat;
		if (plan_.overTheWin != OverTheWin::SavedRules) preferences.tableRules.instantRematch = true;
		return preferences;
	}

	// A controller (the keyboard, when none is kept: a room needs one) and the helper.
	void Setup(const Snapshot& now) {
		if (!now.controllerReady) {
			if (timer_.Every(3)) facade::SubmitRuntimeCommand(commands::Input{now.session.generation, sf4e::input::Action::UseKeyboard});
			if (timer_.Late(20)) Stop("setup", "no controller could be assigned");
			return;
		}
		if (!now.helperReady || !now.canOpenRoom) {
			if (timer_.Late(90)) Stop("setup", "rooms never became available: " + now.helperError);
			return;
		}
		if (plan_.trust && !trusted_ && !ThroughService(now)) return;
		if (plan_.role.door == Door::Opens) {
			commands::HostRoom host;
			host.generation = now.session.generation;
			host.preferences = Preferences(now);
			host.charter.type = plan_.type;
			host.charter.delayPolicy = host.preferences.roomDelayPolicy;
			host.charter.teams = host.preferences.roomTeams;
			// The runtime drops a host whose preferences do not hold without a word: say which part.
			const std::string invalid = host.preferences.InvalidPart();
			if (!invalid.empty()) return Stop("room preferences", invalid);
			if (!facade::SubmitRuntimeCommand(std::move(host))) sfxt::Log("dev room: the runtime refused the command to open a room");
			sfxt::Log("dev room: opening a private room");
			Enter(Stage::Opening);
		} else {
			facade::SubmitRuntimeCommand(commands::SavePreferences{now.session.generation, Preferences(now)});
			Enter(Stage::Join);
		}
	}

	// The own service's steps (DevPublicRoom) before the room's: false while they go on. A public room's steps end in its
	// join, which goes to Opening; a private room's in the trust alone, after which Setup goes on.
	bool ThroughService(const Snapshot& now) {
		if (!service_) {
			service_.emplace(plan_.role.service, Preferences(now).tableRules);
			// A public room is joined, never hosted from here: this copy's settings go first, as the guest's do.
			if (plan_.role.ThroughService())
				facade::SubmitRuntimeCommand(commands::SavePreferences{now.session.generation, Preferences(now)});
		}
		DevPublicRoom::Step step = service_->Tick(now);
		if (!step.stopped.empty()) {
			Stop("service", step.stopped);
			return false;
		}
		if (step.join) {
			if (step.join->createdRules) step.join->charter.teams = plan_.Teams();
			facade::SubmitRuntimeCommand(std::move(*step.join));
			sfxt::Log("dev room: joining the public room");
			Enter(Stage::Opening);
			return false;
		}
		trusted_ = step.trusted;
		return trusted_;
	}

	void Join(const Snapshot& now) {
		const std::string invitation = ReadLine(plan_.inviteFile);
		if (invitation.empty()) {
			if (timer_.Late(300)) Stop("join", "no invitation arrived");
			return;
		}
		if (now.preferences.autoInputDelay != !plan_.fixedDelay || (plan_.fixedDelay && now.preferences.inputDelay != *plan_.fixedDelay)) {
			if (timer_.Late(30)) Stop("join", "this copy's settings were not taken");
			return;
		}
		commands::JoinRoom join;
		join.generation = now.session.generation;
		join.invitation = invitation;
		facade::SubmitRuntimeCommand(std::move(join));
		sfxt::Log("dev room: joining by the invitation in the file");
		Enter(Stage::Opening);
	}

	void Opening(const Snapshot& now) {
		const bool invites = plan_.role.WritesInvitation();
		if (now.session.room == RoomState::Joined && (!invites || !now.invitation.empty())) {
			if (invites && !WriteLine(plan_.inviteFile, now.invitation)) return Stop("room", "the invitation could not be written");
			sfxt::Log("dev room: in the room%s", invites ? "; the invitation is in the file" : "");
			Enter(plan_.role.seat == SeatRule::Rotation ? Stage::Busy : Stage::Seat);
		} else if (!now.session.error.empty()) {
			Stop("room", now.session.error);
		} else if (now.session.room == RoomState::Idle && timer_.Late(kOpeningRetrySeconds) && ++openings_ < kOpenings) {
			// The command was dropped (a press the runtime was not ready for) or the opening failed quietly: again.
			sfxt::Log("dev room: still no room after %u s: asking again (%d of %d)", kOpeningRetrySeconds, openings_ + 1, kOpenings);
			service_.reset();
			Enter(plan_.role.door == Door::Invitation ? Stage::Join : Stage::Setup);
		} else if (timer_.Late(90)) {
			Stop("room", "never joined");
		}
	}

	// A room action at table 0 as the room shows it now (its epoch and revisions).
	static commands::RoomAction TableAction(const Snapshot& now, sf4e::room::ActionKind kind) {
		const auto& room = now.Room();
		commands::RoomAction act;
		act.generation = now.session.generation;
		act.roomAction.kind = kind;
		act.roomAction.table = 0;
		act.roomAction.roomEpoch = room.roomEpoch;
		act.roomAction.revision = room.revision;
		act.roomAction.tableRevision = room.tables[0].revision;
		return act;
	}

	// Another member is in Training (the room's flag, SayTraining).
	static bool OtherTrains(const Snapshot& now) {
		const auto& room = now.Room();
		for (const auto& member : room.members)
			if (member.id != room.localMember && member.training) return true;
		return false;
	}

	// Another member has been in Training for the plan's seconds.
	bool OtherSeenTraining(const Snapshot& now) {
		if (!OtherTrains(now)) return false;
		if (!otherTrainingMs_) otherTrainingMs_ = GetTickCount64();
		return GetTickCount64() - otherTrainingMs_ >= static_cast<ULONGLONG>(plan_.sitAfterSeconds) * 1000;
	}

	// Queue at a busy table, but Watch before play: a late Watch reserves the next
	// game. Don't repeat an accepted reservation or count it as a game watched.
	void Busy(const Snapshot& now) {
		const auto& room = now.Room();
		const auto& table = room.tables[0];
		const bool playing = table.phase == sf4e::room::TablePhase::Playing;
		const bool queued = sf4e::room::PlaceOf(room, room.localMember).kind == sf4e::room::Place::Kind::Queue;
		const bool watching = std::find(table.spectators.begin(), table.spectators.end(), room.localMember) != table.spectators.end();
		if (playing && (queued || (plan_.watchFirst && watching))) {
			watchedGeneration_ = table.matchGeneration;
			sfxt::Log("dev room: %s at the busy table (game %llu)", queued ? "queued" : "watching",
			          static_cast<unsigned long long>(watchedGeneration_));
			Enter(Stage::Seat);
			return;
		}
		const bool canAsk = plan_.watchFirst ? table.p1 && table.p2 && !sf4e::room::WatchesByChoice(table, room.localMember) : playing;
		if (canAsk && timer_.Every(3)) SendTableAction(now, plan_.watchFirst ? sf4e::room::ActionKind::Watch : sf4e::room::ActionKind::Queue, -1);
		if (timer_.Late(300)) Stop("busy", now.helperError.empty() ? "no game for the watcher" : now.helperError);
	}

	void SendTableAction(const Snapshot& now, sf4e::room::ActionKind kind, int seat) {
		commands::RoomAction take = TableAction(now, kind);
		take.roomAction.seat = static_cast<std::int8_t>(seat);
		facade::SubmitRuntimeCommand(std::move(take));
	}

	// The watcher waits for the room's rotation to seat it; one that chose Watch joins the queue once the game it watched
	// is over.
	void SeatWatcher(const Snapshot& now) {
		const auto& room = now.Room();
		const sf4e::room::Place place = sf4e::room::PlaceOf(room, room.localMember);
		if (place.kind == sf4e::room::Place::Kind::Seat) {
			watcherSeat_ = place.seat;
			sfxt::Log("dev room: the watcher is seated as P%d at last", place.seat + 1);
			readyNotBeforeMs_ = GetTickCount64();
			Enter(Stage::Play);
			return;
		}
		const auto& table = room.tables[0];
		const bool watchedOver = table.matchGeneration != watchedGeneration_ || table.phase != sf4e::room::TablePhase::Playing;
		if (place.kind != sf4e::room::Place::Kind::Queue && watchedOver && timer_.Every(3)) {
			sfxt::Log("dev room: the watched game %llu is over: joining the queue", static_cast<unsigned long long>(watchedGeneration_));
			SendTableAction(now, sf4e::room::ActionKind::Queue, -1);
		}
		if (timer_.Late(600)) Stop("seat", "the room never seated the watcher");
	}

	void Seat(const Snapshot& now) {
		if (!plan_.role.FixedSeat()) return SeatWatcher(now);
		if (plan_.sitWhenOtherTrains && now.localSlot != SeatIndex() && !OtherSeenTraining(now)) {
			if (timer_.Late(240)) Stop("seat", "no other member went into Training");
			return;
		}
		const auto& room = now.Room();
		// A public room applies its creator's table setup after joining. Don't
		// take a partner seat in the old layout while that setup is in flight.
		if (plan_.pairPlay && (room.teams != sf4e::room::Teams::Pairs || room.tables[0].rules.pairPlay != PairPlayOf(*plan_.pairPlay))) {
			if (timer_.Late(60)) Stop("seat", "the table never took its team mode");
			return;
		}
		if (now.localSlot == SeatIndex()) {
			sfxt::Log("dev room: seated in seat %d (side %d)", SeatIndex() + 1, sf4e::room::SideOfSeat(room.tables[0], SeatIndex()) + 1);
			if (plan_.leave && plan_.leave->from == Leave::From::Seat) leaveClockMs_ = GetTickCount64();
			readyNotBeforeMs_ = GetTickCount64() + plan_.holdSeconds * 1000ull; // once, at the seat
			Enter(Stage::Play);
			return;
		}
		if (timer_.Every(3)) SendTableAction(now, sf4e::room::ActionKind::Queue, SeatIndex());
		if (timer_.Late(60)) Stop("seat", now.helperError.empty() ? "never taken" : now.helperError);
	}

	// Ready with the picker's pick once every seat is filled and no game is on, again after each game (over its
	// post-match or a cancelled game, as the room's Ready for rematch does), until the set is played. A match counts once
	// its game is Playing.
	void Play(const Snapshot& now) {
		const MatchState match = now.session.match;
		if (match == MatchState::Playing && lastMatch_ != MatchState::Playing) {
			++played_;
			inPlace_ = 0;
			if (plan_.leave && plan_.leave->from == Leave::From::FirstMatch && played_ == 1) leaveClockMs_ = GetTickCount64();
			sfxt::Log("dev room: match %d of %d live", played_, plan_.matches);
		}
		lastMatch_ = match;
		if (LeaveDue()) {
			Enter(Stage::Departing); // Depart sends it from the next tick
			return;
		}
		if (sf4e::netplay::Fighting(match)) {
			RematchOverHeldWin(now);
			Enter(Stage::Play); // the Ready's clock starts again once the game is over
			return;
		}
		if (played_ >= plan_.matches) {
			sfxt::Log("dev room: done: %d match(es) played", played_);
			Enter(Stage::Done);
			return;
		}
		// Off its seat after a game. A copy that answered nothing over the WIN (SFXT_DEV_REMATCH=0) was stood up by the
		// post-match prompt (no answer gives the seat up): it sits down again, as a player back at the table does.
		// Otherwise a set's rotation moved it (SFXT_DEV_SET): its part is over.
		if (played_ >= 1 && sf4e::room::PlaceOf(now.Room(), now.Room().localMember).kind != sf4e::room::Place::Kind::Seat) {
			if (plan_.overTheWin == OverTheWin::AnswerNothing) {
				sfxt::Log("dev room: stood up after match %d (no answer over its WIN): sitting down again", played_);
				Enter(Stage::Seat);
				return;
			}
			sfxt::Log("dev room: done: rotated out after %d match(es)", played_);
			Enter(Stage::Done);
			return;
		}
		if (played_ >= 1 && plan_.recolour) Recolour(*std::exchange(plan_.recolour, std::nullopt));
		const auto& table = now.Room().tables[0];
		if (plan_.waitInTraining && !trained_ && !sf4e::room::Seat(table, SeatIndex() ^ 1).member) return WaitInTraining(now);
		if (!sf4e::room::SeatsFilled(table) || now.session.readyPending) return;
		if (GetTickCount64() < readyNotBeforeMs_) return; // SFXT_DEV_HOLD
		// A promoted player can be ready for several seconds while the previous
		// fighters finish their outro. Never resubmit an already captured pick.
		if (sf4e::room::SeatEditable(table, SeatIndex()) && !now.Room().terminalPending[0] && timer_.Every(5)) {
			commands::Ready ready;
			ready.generation = now.session.generation;
			AddShellPick(ready);
			facade::SubmitRuntimeCommand(std::move(ready));
		}
		if (timer_.Late(180) && GetTickCount64() > readyNotBeforeMs_ + 180000) Stop("ready", now.readyFailure.empty() ? "no game started" : now.readyFailure);
	}

	// Over a WIN held for the post-match prompt (a table with Instant rematch), Rematch with the same pick once the prompt
	// is up (the WIN screen), once per game, as a player presses it there: both copies' choices go on in place. A game that went on in place counts as a match.
	void RematchOverHeldWin(const Snapshot& now) {
		const RoomBattle& battle = RoomBattles();
		if (battle.GamesPlayedInPlace() > inPlace_) {
			inPlace_ = battle.GamesPlayedInPlace();
			++played_;
			sfxt::Log("dev room: match %d of %d live (in place)", played_, plan_.matches);
		}
		if (plan_.overTheWin == OverTheWin::AnswerNothing || !battle.ResultHeld() || !battle.ResultScreenShown() || played_ >= plan_.matches ||
			rematchSentFor_ == played_)
			return;
		rematchSentFor_ = played_;
		commands::Ready ready;
		ready.generation = now.session.generation;
		ready.rematch = true;
		AddShellPick(ready);
		facade::SubmitRuntimeCommand(std::move(ready));
		sfxt::Log("dev room: Rematch over the held WIN of match %d", played_);
	}

	// SFXT_DEV_LEAVE's moment: this copy leaves, or as the host kicks the other member or closes the room.
	// Stage::Departing: the departure sent again every 3 s (a command sent while the room settles may be dropped) until
	// it has happened: this copy out of the room, or (the host's kick or close) no other member left in it.
	void Depart(const Snapshot& now) {
		const Leave& leave = *plan_.leave;
		if (leave.how == Leave::How::Quit) return Quit(leave);
		const auto& room = now.Room();
		const bool alone = room.members.size() <= 1;
		const bool departed = now.session.room == RoomState::Idle || (leave.how != Leave::How::Leave && alone);
		const char* what = leave.how == Leave::How::Leave ? "left the room" : leave.how == Leave::How::Kick ? "kicked the other member" : "closed the room";
		if (departed) {
			sfxt::Log("dev room: done: %s %d s %s (SFXT_DEV_LEAVE)", what, leave.seconds,
			          leave.from == Leave::From::Seat ? "after its seat" : "into its first match");
			Enter(Stage::Done);
			return;
		}
		if (timer_.Late(30)) return Stop("departure", std::string(what) + " did not take");
		if (!timer_.Every(3)) return;
		if (leave.how == Leave::How::Leave) {
			facade::SubmitRuntimeCommand(commands::LeaveRoom{now.session.generation});
			return;
		}
		commands::RoomAction act;
		act.generation = now.session.generation;
		act.roomAction.kind = leave.how == Leave::How::Kick ? sf4e::room::ActionKind::Kick : sf4e::room::ActionKind::Close;
		act.roomAction.roomEpoch = room.roomEpoch;
		act.roomAction.revision = room.revision;
		for (const auto& member : room.members)
			if (member.id != room.localMember) act.roomAction.target = member.id;
		facade::SubmitRuntimeCommand(std::move(act));
	}

	// SFXT_DEV_LEAVE's quit: ExitProcess on a thread of its own, once; the process ends there.
	void Quit(const Leave& leave) {
		sfxt::Log("dev room: done: quitting the game %d s %s, off the game thread (SFXT_DEV_LEAVE)", leave.seconds,
		          leave.from == Leave::From::Seat ? "after its seat" : "into its first match");
		Enter(Stage::Done);
		const HANDLE thread = CreateThread(nullptr, 0, [](void*) -> DWORD { ExitProcess(0); }, nullptr, 0, nullptr);
		if (thread) CloseHandle(thread);
		else Stop("departure", "no thread to quit from");
	}

	// SFXT_DEV_RECOLOUR, once the first match is over: the pick the next Ready carries, in other colours.
	static void Recolour(const std::array<int, 2>& colours) {
		PlayerPick pick = CurrentPick(Whose::Player);
		pick.team.point.colour = colours[0];
		pick.team.partner.colour = colours[1];
		const PlayerPick& stored = SetPick(pick, Whose::Player);
		sfxt::Log("dev room: the pick's colours for the next match: point %d, partner %d (asked %d, %d; SFXT_DEV_RECOLOUR)",
		          stored.team.point.colour, stored.team.partner.colour, colours[0], colours[1]);
	}

	// Alone at the table: the room's Wait in Training, asked again until a Training battle runs.
	void WaitInTraining(const Snapshot& now) {
		if (ReadTrainingView().available) {
			trained_ = true;
			sfxt::Log("dev room: waiting in Training for an opponent");
			return;
		}
		if (timer_.Every(5)) facade::SubmitRuntimeCommand(commands::Training{now.session.generation, sf4e::TrainingEntry::Room});
		if (timer_.Late(120)) Stop("training", "no Training battle started");
	}

	Plan plan_;
	Stage stage_ = Stage::Setup;
	// The own service's steps, while they go on, and whether they ended in its trust.
	std::optional<DevPublicRoom> service_;
	bool trusted_ = false;
	bool trained_ = false;
	// SFXT_DEV_LEAVE's clock: from the seat or the first match going live (0: not started).
	bool LeaveDue() const {
		return plan_.leave && leaveClockMs_ && GetTickCount64() - leaveClockMs_ > static_cast<ULONGLONG>(plan_.leave->seconds) * 1000;
	}

	DevStepTimer timer_; // the stage's
	ULONGLONG leaveClockMs_ = 0, readyNotBeforeMs_ = 0, otherTrainingMs_ = 0;
	int played_ = 0;
	unsigned inPlace_ = 0;    // the battle's games that went on in place, as counted
	int rematchSentFor_ = 0;  // the match whose held WIN this copy chose Rematch over
	int watcherSeat_ = -1;                  // the watcher's seat, once the room gave it one
	std::uint64_t watchedGeneration_ = 0;   // the game the watcher first queued at or watched
	int openings_ = 0; // room openings (host) or joins (guest) asked for beyond the first
	MatchState lastMatch_ = MatchState::None;
};

std::optional<DevRoom>& TheDevRoom() {
	static std::optional<DevRoom> room = [] {
		std::optional<DevRoom> made;
		if (std::optional<Plan> plan = ReadPlan()) made.emplace(std::move(*plan));
		return made;
	}();
	return room;
}

// GGPO's ports beside the room's (DevRoom.hxx).
constexpr std::uint16_t kProxyBind = 2000, kProxyRemote = 2001;

} // namespace

// SFXT_DEV_EDIT=point|partner[,<seconds>|,ready]: that fighter's visit to the game's editor asked for as "Customize
// colours" asks for it, at the main menu or under the shell; in a room (or with SFXT_DEV_ROOM, once in one) only seated
// with both seats filled. With seconds, that long after it first could be, then every two seconds while the room refuses
// it, until one starts; with "ready", once, the first frame the seat is Ready (the refusal's check).
static void TickDevEdit() {
	static const char* setting = std::getenv("SFXT_DEV_EDIT");
	static const bool roomRun = std::getenv("SFXT_DEV_ROOM") != nullptr;
	static bool done = false;
	static ULONGLONG nextTry = 0;
	if (done || !setting || !*setting) return;
	const sfxt::game::Screen screen = sfxt::game::CurrentScreen();
	if (screen != sfxt::game::Screen::MainMenu && screen != sfxt::game::Screen::EnteringCustomize &&
	    screen != sfxt::game::Screen::Customizing)
		return;
	const std::shared_ptr<const Snapshot> snapshot = facade::GetRuntimeSnapshotShared();
	const bool inRoom = snapshot->session.room != RoomState::Idle;
	const auto& room = snapshot->Room();
	const sf4e::room::Place place = sf4e::room::PlaceOf(room, room.localMember);
	const bool seatedFull = place.kind == sf4e::room::Place::Kind::Seat && sf4e::room::SeatsFilled(room.tables[static_cast<std::size_t>(place.table)]);
	if ((roomRun && !inRoom) || (inRoom && !seatedFull)) return;
	const char* comma = std::strchr(setting, ',');
	const bool whenReady = comma && std::strcmp(comma + 1, "ready") == 0;
	if (whenReady && costumes::Seat() != costumes::SeatState::Ready) return;
	const ULONGLONG now = GetTickCount64();
	if (!nextTry) nextTry = now + (comma && !whenReady ? std::strtoull(comma + 1, nullptr, 10) * 1000 : 0);
	if (now < nextTry) return;
	nextTry = now + 2000;
	const picks::SfxtFighter& member =
		std::strncmp(setting, "partner", 7) == 0 ? CurrentPick(Whose::Player).team.partner : CurrentPick(Whose::Player).team.point;
	done = !costumes::Edit(member.id, member.costume, looks::CustomSlotOf(member.colour).value_or(0)) || whenReady;
}

void TickDevRoom() {
	TickDevEdit();
	TickDevMesh();  // DevMesh.hxx
	TickDevTrainingSwitches(); // DevTraining.hxx
	TickDevReplay();           // DevReplay.hxx
	if (std::optional<DevRoom>& room = TheDevRoom()) room->Tick();
}

void RouteThroughDevProxy(sfxt::netplay::GgpoLink& link) {
	wchar_t file[MAX_PATH] = {};
	const DWORD length = GetEnvironmentVariableW(L"SFXT_DEV_GGPO_PROXY", file, MAX_PATH);
	if (!length || length >= MAX_PATH) return;
	const std::uint16_t room = link.localPort, helper = link.remote.port;
	link.localPort = static_cast<std::uint16_t>(room + kProxyBind);
	link.remote.port = static_cast<std::uint16_t>(room + kProxyRemote);
	char line[64];
	std::snprintf(line, sizeof line, "%u %u %u %u", room, helper, link.localPort, link.remote.port);
	const bool written = WriteLine(file, line);
	sfxt::Log("dev room: GGPO through a proxy: %s%s", line, written ? "" : " (the file could not be written)");
}

void TunePacingFromSwitch(sfxt::battle::NetplayBattle& battle) {
	const char* value = std::getenv("SFXT_PACE");
	if (!value || !*value) return;
	sfxt::netplay::PaceTuning tuning;
	if (std::sscanf(value, "%lf,%lf,%lf", &tuning.deadZoneFrames, &tuning.gain, &tuning.smoothing) != 3) {
		sfxt::Log("netplay: SFXT_PACE=%s is not <dead zone>,<gain>,<smoothing>: the default pacing", value);
		return;
	}
	battle.TunePacing(tuning);
	sfxt::Log("netplay: pacing tuned: dead zone %.2f frames, gain %.4f, smoothing %.4f", tuning.deadZoneFrames, tuning.gain,
	          tuning.smoothing);
}

} // namespace sfxte
