#pragma once
// One machine's side of the room (RoomModel.hxx) over the bridge's room lines (RoomProtocol.hxx). The host keeps the
// Authority, applies its own player's asks and its guests', and broadcasts the state after a change, once per
// TakeSends at most. A guest says hello when the host is up (and again while the host's state does not list it: a
// line can be lost when its seat comes back), sends its player's asks and takes the host's states.
// Both sides see the same events: a match starts (the description every machine forces), a result came in, the room
// closed for this machine.
// Pure: the sidecar feeds it EmberNet's members (I6) and the room lines it polls, and sends what TakeSends returns
// with EmberNet_SendLine. The START package does that and acts on the events; nothing here starts a battle.
#include "RoomModel.hxx"

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sfxt::room {

// A member of the bridge's room this frame (EmberNetMember, I6). rttMs is the bridge's MEMBER round trip, -1 or
// kRttUnknown while it has none.
constexpr int kRttUnknown = 0xFFFF;
struct Peer {
	int seat = -1, gen = 0;
	bool up = false;
	int rttMs = -1;
	std::string name;
};

// A guest that said hello and has no state from the host after this long tells its player the host's Ember may be
// older (one without the room ignores its lines, I12). It keeps waiting: a host's sidecar loading or in a battle
// reads its lines late.
constexpr std::uint32_t kHelloWaitMs = 10000;

// A line for EmberNet_SendLine: `to` a seat, or -1 for every other member.
struct Send {
	int to = -1;
	std::string line;
	bool operator==(const Send& o) const { return to == o.to && line == o.line; }
};

struct Event {
	enum class Kind { Start, Result, Closed };
	Kind kind = Kind::Closed;
	Match match;        // Start
	Result result;      // Result
	std::string why;    // Closed
};

class Client {
public:
	// This machine hosts: it is seat 0, the Authority's host.
	static Client Host(std::string name, std::string fingerprint);
	// This machine joined: it says hello once seated with the host up.
	static Client Guest(std::string name, std::string fingerprint);

	bool IsHost() const { return authority_.has_value(); }
	// This machine's member id (its bridge seat), -1 until the bridge has seated it.
	int Self() const { return self_; }
	// The room as this machine knows it: nullptr until a guest has the host's first state.
	const State* Room() const;
	// Why the room is over for this machine, "" while it runs.
	const std::string& Closed() const { return closed_; }
	// The bridge's members, as OnMembers last had them, and the one on `seat` (nullptr when it has none).
	const std::vector<Peer>& Peers() const { return peers_; }
	const Peer* PeerAt(int seat) const;
	// Host: the seat's member runs another room version and was refused.
	bool Refused(int seat) const;
	// Host: the game data fingerprint the seat's last hello carried ("" for none), so a member on other game data can
	// be logged with what it runs.
	const std::string& HelloFingerprint(int seat) const;
	// This machine's own fingerprint, as its hello says it (a guest) or the room compares against (the host).
	const std::string& Fingerprint() const { return fingerprint_; }
	// Guest: its hello has had no answer for kHelloWaitMs (as of the last OnMembers).
	bool HostSilent() const;

	// EmberNet's members this frame (or four times a second) and this machine's seat (-1 not seated), at `nowMs` (any
	// steady millisecond tick).
	void OnMembers(std::uint32_t nowMs, int selfSeat, const std::vector<Peer>& peers);
	// A line from `from`. False when it is not a room line, for the channel's other readers (I8).
	bool OnLine(int from, std::string_view line);

	// The local player's asks: the host applies them, a guest sends them to the host.
	void SetPick(const Pick& pick);
	void SetReady(bool ready, int delay);
	void SetRole(Role role);
	// The host's own; a guest's call does nothing.
	void SetRules(const Rules& rules);
	void SetListed(bool listed);
	// The host starts the match when StartBlocker allows it; `random` draws a random stage.
	bool Start(std::uint32_t random);
	// This machine's battle of `match` ended so (the START package, at the result screen or when the session ends), or
	// its session could not open (Failed, and why).
	void Report(std::uint32_t match, Outcome outcome, const std::string& why = {});

	std::vector<Send> TakeSends();
	std::vector<Event> TakeEvents();

private:
	Client(std::string name, std::string fingerprint, bool host);
	void Ask(const std::string& line);
	void Hello(int hostGen);
	void Close(std::string why);
	// Events from one state to the next, the same on every machine.
	void Observe(const State& next);
	// Host: broadcasts the state when it changed since the last broadcast.
	void Publish();

	std::string name_, fingerprint_;
	std::optional<Authority> authority_;
	std::optional<State> state_;        // a guest's copy of the host's; the host's last published
	int self_ = -1;
	std::string closed_;
	std::vector<Peer> peers_;
	std::vector<Send> sends_;
	std::vector<Event> events_;
	// Host, per bridge seat: the member generation that joined (0 joined before its MEMBER up was seen, -1 none), and
	// whether it was refused for another version.
	std::array<int, kMaxMembers> joined_{-1, -1, -1, -1, -1, -1};
	std::array<bool, kMaxMembers> refused_{};
	std::array<std::string, kMaxMembers> hellos_; // the fingerprint of each seat's last hello
	// Guest: the host generation it said hello to, its own seat's generation then (0 while the bridge had not listed
	// it), and when it last said hello; the tick of the last OnMembers.
	int helloGen_ = -1, selfGen_ = 0;
	std::uint32_t helloAt_ = 0, now_ = 0;
};

} // namespace sfxt::room
