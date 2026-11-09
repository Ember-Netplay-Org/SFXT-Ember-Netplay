#include "RoomLink.hxx"
#include "EmberNetClient.hxx"
#include "Expiry.hxx"
#include "Instance.hxx"
#include "NativeRoom.hxx"
#include "OnlineLobby.hxx"
#include "Room.hxx"
#include "Sfxt.hxx"
#include "ui/EmberOnline.hxx"

#include <ui/ApplicationShell.hxx>
#include <ui/GameMenu.hxx>

#include <windows.h>
#include <algorithm>
#include <deque>
#include <memory>
#include <mutex>

namespace sfxt::roomlink {
namespace {

// The room is read by the line pumps (the game's thread and Present's) and drawn on Present's.
std::recursive_mutex g_lock;
std::deque<room::Match> g_matches;

native::Origin BootOrigin(std::string& code) {
	const instance::RoomSpec spec = instance::BootRoom();
	code = spec.ticket;
	switch (spec.kind) {
	case instance::RoomKind::Host: return native::Origin::Host;
	case instance::RoomKind::Join: return native::Origin::Join;
	case instance::RoomKind::Hub: return native::Origin::Hub;
	case instance::RoomKind::None:
	case instance::RoomKind::Invalid: break;
	}
	return native::Origin::None;
}

// The player's name as xlive gives it to the bridge (BUILD_PLAN I1: the Windows user name, ASCII, at most 15
// characters, else "Player"), so the room and Settings start from the name the others see.
std::string UserName() {
	char name[64]{};
	DWORD size = sizeof name;
	std::string out;
	if (GetUserNameA(name, &size))
		for (const char* c = name; *c && out.size() < room::kMaxNameBytes; ++c)
			if (*c > 32 && *c < 127) out += *c;
	return out.empty() ? "Player" : out;
}

ember::Online& Room() {
	static ember::Online online = [] {
		std::string code;
		const native::Origin boot = BootOrigin(code);
		ember::Online o(boot, code);
		auto prefs = o.Preferences();
		prefs.displayName = UserName();
		o.SetPreferences(prefs);
		return o;
	}();
	return online;
}

sf4e::ui::ApplicationShell& Shell() {
	static sf4e::ui::ApplicationShell shell;
	return shell;
}

// EmberNet and the bridge this frame, as the native room read them.
native::Inputs Inputs() {
	native::Inputs in;
	EmberNetClient& net = EmberNetClient::Get();
	in.seated = net.Self(in.self);
	EmberNetMember members[native::kMaxMembers]{};
	const int count = (std::min)(net.Members(members, native::kMaxMembers), native::kMaxMembers);
	in.members.assign(members, members + (std::max)(count, 0));
	in.ticket = NetTicket();
	in.codeNote = NetCodeNote();
	in.netStatus = NetStatus();
	if (!expiry::OnlineAllowed()) in.blocked = expiry::Reason();
	in.warning = expiry::Incompatible();
	in.version = RoomVersion();
	in.rooms = ListedRoomsNow(in.listing);
	return in;
}

// SC1's native spawn does the bridge's part (NetHost and NetJoin start `sfxt-bridge host|join`); FLOW then takes the
// player on towards the game's lobby (StartNativeRoom arms it, NetLeave ends it).
void Do(const native::Effect& effect) {
	switch (effect.kind) {
	case native::Effect::Kind::None: return;
	case native::Effect::Kind::Host: Log("room: ember host"); NetHost(); return;
	case native::Effect::Kind::Join: Log("room: ember join %s", effect.text.c_str()); NetJoin(effect.text.c_str()); return;
	case native::Effect::Kind::Leave: Log("room: ember leave"); NetLeave(); return;
	case native::Effect::Kind::List: NetListRooms(); return;
	case native::Effect::Kind::SetPublic: Log("room: ember %s", effect.text.empty() ? "private" : "public"); NetPublic(effect.text); return;
	case native::Effect::Kind::Close: CloseRoomOverlay(); return;
	}
}

void PumpLocked(const native::Inputs& in) {
	ember::Online& room = Room();
	room.Pump(GetTickCount(), in);
	EmberNetClient& net = EmberNetClient::Get();
	for (const room::Send& send : room.TakeSends()) net.SendLine(send.to, send.line.c_str());
	for (room::Event& e : room.TakeEvents()) {
		if (e.kind == room::Event::Kind::Start) {
			Log("room: match %u starts (%zu machines, %zu watching)", e.match.id, e.match.machines.size(), e.match.spectators.size());
			g_matches.push_back(std::move(e.match));
		} else if (e.kind == room::Event::Kind::Closed) {
			Log("room: closed for this machine: %s", e.why.c_str());
		}
	}
	// A room the host listed (Create's Public): the bridge's `!public` words, once seated.
	static bool listed;
	const room::State* s = room.Client() ? room.Client()->Room() : nullptr;
	const bool wants = s && s->listed && room.Client()->IsHost() && in.seated;
	if (wants != listed) {
		listed = wants;
		if (wants || in.seated) NetPublic(wants ? in.version + " " + room.Preferences().displayName : std::string());
	}
}

} // namespace

bool OnLine(int from, const std::string& line) {
	std::lock_guard<std::recursive_mutex> hold(g_lock);
	return Room().OnLine(from, line);
}

void Pump() {
	const native::Inputs in = Inputs();
	std::lock_guard<std::recursive_mutex> hold(g_lock);
	PumpLocked(in);
}

std::optional<room::Match> TakeMatch() {
	std::lock_guard<std::recursive_mutex> hold(g_lock);
	if (g_matches.empty()) return std::nullopt;
	room::Match match = std::move(g_matches.front());
	g_matches.pop_front();
	return match;
}

void Report(std::uint32_t match, room::Outcome outcome, const std::string& why) {
	std::lock_guard<std::recursive_mutex> hold(g_lock);
	if (room::Client* client = Room().Client()) client->Report(match, outcome, why);
}

bool Curtain() { return lobby::Walking(); }

void Frame() {
	const native::Inputs in = Inputs();
	std::vector<native::Effect> effects;
	{
		std::lock_guard<std::recursive_mutex> hold(g_lock);
		PumpLocked(in);
		effects = Room().Frame(Shell(), in);
	}
	for (const native::Effect& e : effects) Do(e);
}

void FrameCurtain() {
	const native::Inputs in = Inputs();
	std::lock_guard<std::recursive_mutex> hold(g_lock);
	PumpLocked(in);
	// The game's menus are FLOW's now: Ember's screens show, and take no press.
	sf4e::ui::SetMenuInput({});
	Room().Frame(Shell(), in);
}

} // namespace sfxt::roomlink
