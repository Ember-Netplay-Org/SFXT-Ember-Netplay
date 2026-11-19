#pragma once

#include <atomic>
#include <mutex>
#include <string>

#include "EmberNet.h"

// The sidecar's side of EmberNet (BUILD_PLAN §2 I6): Ember's xlive.dll tells it about the room. Every call is safe
// without it (the game folder's own xlive.dll, SFXT_XLIVE=game): the answers are then "no EmberNet, no seat", and the
// sidecar keeps its legacy room.
namespace sfxt {

class EmberNetClient {
public:
	// The process's client. It resolves the exports on first use once xlive.dll is loaded: the game imports xlive.dll,
	// so by the time the menus run it is there, but not necessarily during the sidecar's DllMain.
	static EmberNetClient& Get();

	// EmberNet_Version, 0 when xlive.dll has no EmberNet (or is not loaded yet).
	int Version();
	bool Present() { return Version() > 0; }
	// The seat xlive holds in the room, false before the bridge or hub gave one.
	bool Self(EmberNetMember& out);
	// Members, self included; 0 without EmberNet.
	int Members(EmberNetMember* out, int max);
	bool SendLine(int seat, const char* utf8);
	bool PollLine(int& fromSeat, std::string& line);
	int PortBase();
	int SessionStarts();
	// HOOKS: EmberNet_AcceptRoomInvite (1 posted, 0 not yet, -1 never here), or -2 when this xlive.dll has no such export
	// (optional, I6: an older Ember xlive is still Ember's).
	int AcceptRoomInvite();
	// NAME: EmberNet_SetName (1 the name now, 0 kept for SFXT_NAME, -1 xlive not up yet), or -2 when this xlive.dll has
	// no such export (optional, I6).
	int SetName(const std::string& name);

private:
	EmberNetClient() = default;
	bool Resolve();

	// Set once xlive.dll was found, with all seven exports or none: the pointers below never change after that.
	std::atomic<bool> settled_{false};
	std::mutex resolving_;
	EmberNet_VersionFn version_ = nullptr;
	EmberNet_SelfFn self_ = nullptr;
	EmberNet_MembersFn members_ = nullptr;
	EmberNet_SendLineFn sendLine_ = nullptr;
	EmberNet_PollLineFn pollLine_ = nullptr;
	EmberNet_PortBaseFn portBase_ = nullptr;
	EmberNet_SessionStartsFn sessionStarts_ = nullptr;
	EmberNet_AcceptRoomInviteFn acceptRoomInvite_ = nullptr; // optional: null on an older Ember xlive
	EmberNet_SetNameFn setName_ = nullptr;                   // optional: null on an older Ember xlive
};

// SFXT_NATIVE_ONLINE (D15): on by default when Ember's xlive answers (version > 0); "0" turns it off.
bool NativeOnlineEnabled(const char* nativeOnlineEnv, int emberNetVersion);

// What the main menu's online item does (D15, D10): the game's own online flow only for an instance that already has
// a seat in an Ember room, so its Search can only find that room's host. Otherwise the room overlay opens first.
enum class OnlineItem { Native, RoomOverlay };
OnlineItem ChooseOnlineItem(const char* nativeOnlineEnv, int emberNetVersion, bool seated);

// "a.b.c.d" of an I1 IN_ADDR as EmberNet hands it (network order in memory: 00 00 g s+1).
std::string FormatIna(unsigned ina);

// The I10 "online: seat <s> gen <g> ina <a.b.c.d>" line, each time EmberNet reports a new seat or generation. Call it
// every menu or battle frame: it asks xlive at most twice a second.
void PollOnlineSeat();

} // namespace sfxt
