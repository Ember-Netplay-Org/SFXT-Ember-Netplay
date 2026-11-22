// Identity (BUILD_PLAN §2 I1, XLIVE_API §4): the XUID rules in their order (SFXT_XUID, SFXT_INSTANCE, the machine
// hash), the name rules (printable ASCII, 15 characters, "Player"), the offline XUID kept, and the sign-in ordinals
// answering with that identity: user 0 signed in to LIVE from the first call, users 1..3 not.
#include "Identity.hxx"
#include "session_peer.hxx"
#include "test_support.hxx"

using namespace xlive;
using xlive::fake::FakeHub;
using xlive::test::Peer;

namespace {

void HashIsFnv1a64() {
	CHECK_EQ(Fnv1a64(""), 0xCBF29CE484222325ull);
	CHECK_EQ(Fnv1a64("a"), 0xAF63DC4C8601EC8Cull);   // the published FNV-1a 64 test vector
	CHECK_EQ(Fnv1a64("foobar"), 0x85944171F73967E8ull);
}

void XuidRulesInOrder() {
	IdentitySources s;
	s.machineGuid = "6f1f2a3c-0000-4000-8000-123456789abc";
	s.windowsUser = "fraccie";

	// The machine hash: prefix 0x0009, the low 48 bits of FNV1a64(MachineGuid ‖ name), stable for the same inputs.
	Identity hashed = MakeIdentity(s);
	CHECK_EQ(hashed.xuid, kXuidOnlinePrefix | (Fnv1a64(s.machineGuid + "fraccie") & kXuidHashMask));
	CHECK_EQ(hashed.xuid >> 48, 0x0009ull);
	CHECK_EQ(MakeIdentity(s).xuid, hashed.xuid);
	IdentitySources otherMachine = s;
	otherMachine.machineGuid = "another";
	CHECK(MakeIdentity(otherMachine).xuid != hashed.xuid);
	IdentitySources otherName = s;
	otherName.name = "sokiee";
	CHECK(MakeIdentity(otherName).xuid != hashed.xuid);   // the name is part of the hash

	// SFXT_INSTANCE beats the hash.
	s.instance = "3";
	CHECK_EQ(MakeIdentity(s).xuid, 0x00090000E2E00003ull);
	s.instance = "not a number";
	CHECK_EQ(MakeIdentity(s).xuid, hashed.xuid);   // ignored when it does not parse
	s.instance = "12";

	// SFXT_XUID beats both, with or without 0x.
	s.xuidHex = "0x0009000012345678";
	CHECK_EQ(MakeIdentity(s).xuid, 0x0009000012345678ull);
	s.xuidHex = "00090000ABCDEF01";
	CHECK_EQ(MakeIdentity(s).xuid, 0x00090000ABCDEF01ull);
	s.xuidHex = "nope";
	CHECK_EQ(MakeIdentity(s).xuid, 0x00090000E2E0000Cull);   // falls back to the instance
	s.xuidHex = "0";
	CHECK_EQ(MakeIdentity(s).xuid, 0x00090000E2E0000Cull);   // a zero XUID is no XUID

	CHECK_EQ(MakeIdentity(s).offlineXuid, kOfflineXuid);
	CHECK_EQ(kOfflineXuid, 0x1000100010001000ull);
}

void NameRules() {
	CHECK_EQ(CleanUserName("sokiee"), std::string("sokiee"));
	CHECK_EQ(CleanUserName("A Very Long Gamertag Indeed"), std::string("A Very Long Gam"));
	CHECK_EQ(CleanUserName("A Very Long Gamertag Indeed").size(), kMaxUserName);
	CHECK_EQ(CleanUserName("tab\there\x01"), std::string("tabhere"));
	CHECK_EQ(CleanUserName("\xC3\x8Bmber"), std::string("mber"));   // UTF-8 bytes are not ASCII
	CHECK_EQ(CleanUserName(""), std::string("Player"));
	CHECK_EQ(CleanUserName("\xC3\x8B"), std::string("Player"));

	IdentitySources s;
	s.windowsUser = "winuser";
	CHECK_EQ(MakeIdentity(s).name, std::string("winuser"));
	CHECK(!MakeIdentity(s).nameFixed);
	s.name = "fromenv";
	CHECK_EQ(MakeIdentity(s).name, std::string("fromenv"));
	CHECK(MakeIdentity(s).nameFixed);
	s.name = "";
	s.windowsUser = "";
	CHECK_EQ(MakeIdentity(s).name, std::string("Player"));
}

// NAME: Settings' saved name beats the Windows user, SFXT_NAME beats both, and the XUID never follows the saved name.
void SavedNameRules() {
	IdentitySources s;
	s.machineGuid = "6f1f2a3c-0000-4000-8000-123456789abc";
	s.windowsUser = "winuser";
	const uint64_t xuid = MakeIdentity(s).xuid;
	s.savedName = "Sokiee";
	CHECK_EQ(MakeIdentity(s).name, std::string("Sokiee"));
	CHECK(!MakeIdentity(s).nameFixed);
	CHECK_EQ(MakeIdentity(s).xuid, xuid);   // a rename keeps the XUID
	s.savedName = "A Very Long Gamertag Indeed";
	CHECK_EQ(MakeIdentity(s).name, std::string("A Very Long Gam"));
	s.savedName = "\xC3\x8B\xC3\x8B";   // nothing printable left: the Windows user, not "Player"
	CHECK_EQ(MakeIdentity(s).name, std::string("winuser"));
	s.savedName = "   ";
	CHECK_EQ(MakeIdentity(s).name, std::string("winuser"));
	s.savedName = "  Bob  ";   // the room's rule: no spaces around it
	CHECK_EQ(MakeIdentity(s).name, std::string("Bob"));
	CHECK_EQ(MakeIdentity(s).fallbackName, std::string("winuser"));
	s.windowsUser = " John Smith ";   // spaces inside a Windows user stay; the XUID hash keeps the name as it was
	s.savedName.reset();
	CHECK_EQ(MakeIdentity(s).name, std::string("John Smith"));
	CHECK_EQ(MakeIdentity(s).xuid, kXuidOnlinePrefix | (Fnv1a64(s.machineGuid + " John Smith ") & kXuidHashMask));
	s.windowsUser = "winuser";
	s.savedName = "Sokiee";
	s.name = "fromenv";
	CHECK_EQ(MakeIdentity(s).name, std::string("fromenv"));
	CHECK_EQ(MakeIdentity(s).xuid, kXuidOnlinePrefix | (Fnv1a64(s.machineGuid + "fromenv") & kXuidHashMask));

	CHECK(SavedDisplayName(R"({"version":1,"player":{"displayName":"Sokiee","inputDelay":2}})") == std::optional<std::string>("Sokiee"));
	CHECK(!SavedDisplayName(R"({"version":2,"player":{"displayName":"Sokiee"}})"));   // another build's file
	CHECK(!SavedDisplayName(R"({"player":{"displayName":"Sokiee"}})"));
	CHECK(!SavedDisplayName(R"({"version":1,"player":{"displayName":7}})"));
	CHECK(!SavedDisplayName(R"({"version":1,"player":{}})"));
	CHECK(!SavedDisplayName(R"({"version":1,"player":{"displayName":""}})"));   // names the sidecar does not load
	CHECK(!SavedDisplayName(R"({"version":1,"player":{"displayName":"tab	here"}})"));
	CHECK(!SavedDisplayName(R"({"version":1,"player":{"displayName":"0123456789012345678901234567890123"}})"));

	CHECK(DisplayName("  Bob  ") == std::optional<std::string>("Bob"));
	CHECK(DisplayName("\xC3\x8Bmber") == std::optional<std::string>("mber"));
	CHECK(!DisplayName("   "));
	CHECK(!DisplayName(""));
	CHECK(!SavedDisplayName(R"({"version":1,"player":"Sokiee"})"));
	CHECK(!SavedDisplayName("[1,2]"));
	CHECK(!SavedDisplayName("{not json"));
	CHECK(!SavedDisplayName(""));
}

void EnvironmentIsRead() {
	SetEnvironmentVariableA("SFXT_XUID", nullptr);
	SetEnvironmentVariableA("SFXT_INSTANCE", "7");
	SetEnvironmentVariableA("SFXT_NAME", "envname");
	Identity id = IdentityFromEnvironment();
	CHECK_EQ(id.xuid, 0x00090000E2E00007ull);
	CHECK_EQ(id.name, std::string("envname"));
	SetEnvironmentVariableA("SFXT_INSTANCE", nullptr);
	SetEnvironmentVariableA("SFXT_NAME", nullptr);
	IdentitySources s = ReadIdentitySources();
	CHECK(!s.instance && !s.name);
	CHECK_EQ(IdentityFromEnvironment().xuid >> 48, 0x0009ull);
}

void SigninAnswersWithTheIdentity() {
	// Before XLiveInitializeEx there is no Context: nobody is signed in.
	CHECK_EQ(api::XUserGetSigninState(0), kSigninNotSignedIn);

	FakeHub hub;
	Peer peer(hub, 0x00090000E2E00001ull, "sokiee");
	peer.Start();
	hub.Pump();
	peer.On([&] {
		for (int frame = 0; frame < 100; ++frame) {
			CHECK_EQ(api::XUserGetSigninState(0), kSigninToLive);
			CHECK_EQ(api::XUserGetSigninState(1), kSigninNotSignedIn);
		}

		XUSER_SIGNIN_INFO info;
		std::memset(&info, 0xCC, sizeof info);
		CHECK_EQ(api::XUserGetSigninInfo(0, kSigninInfoOnlineXuidOnly, &info), DWORD{ERROR_SUCCESS});
		CHECK_EQ(info.xuid, 0x00090000E2E00001ull);
		CHECK_EQ(info.dwInfoFlags, kUserInfoLiveEnabled);   // never the guest bit
		CHECK_EQ(info.UserSigninState, kSigninToLive);
		CHECK_EQ(info.dwGuestNumber, 0u);
		CHECK_EQ(std::string(info.szUserName), std::string("sokiee"));
		CHECK_EQ(api::XUserGetSigninInfo(0, kSigninInfoOfflineXuidOnly, &info), DWORD{ERROR_SUCCESS});
		CHECK_EQ(info.xuid, kOfflineXuid);
		CHECK_EQ(api::XUserGetSigninInfo(0, 0, &info), DWORD{ERROR_SUCCESS});
		CHECK_EQ(info.xuid, 0x00090000E2E00001ull);
		CHECK_EQ(api::XUserGetSigninInfo(1, kSigninInfoOnlineXuidOnly, &info), kErrorNotSignedIn);
		CHECK_EQ(info.xuid, 0ull);

		XUID xuid = 0;
		CHECK_EQ(api::XUserGetXUID(0, &xuid), DWORD{ERROR_SUCCESS});
		CHECK_EQ(xuid, 0x00090000E2E00001ull);
		CHECK_EQ(api::XUserGetXUID(2, &xuid), kErrorNotSignedIn);

		char name[16];
		CHECK_EQ(api::XUserGetName(0, name, sizeof name), DWORD{ERROR_SUCCESS});
		CHECK_EQ(std::string(name), std::string("sokiee"));
		char shortName[4];
		CHECK_EQ(api::XUserGetName(0, shortName, sizeof shortName), DWORD{ERROR_SUCCESS});
		CHECK_EQ(std::string(shortName), std::string("sok"));
		CHECK_EQ(api::XUserGetName(1, name, sizeof name), kErrorNotSignedIn);
		CHECK_EQ(name[0], '\0');

		BOOL granted = FALSE;
		for (DWORD privilege : {kPrivilegeMultiplayerSessions, kPrivilegeCommunications,
				 kPrivilegeCommunicationsFriendsOnly}) {
			granted = FALSE;
			CHECK_EQ(api::XUserCheckPrivilege(0, privilege, &granted), DWORD{ERROR_SUCCESS});
			CHECK(granted);
		}
		CHECK_EQ(api::XUserCheckPrivilege(0, 255, &granted), DWORD{ERROR_SUCCESS});
		CHECK(!granted);
		CHECK_EQ(api::XUserCheckPrivilege(1, kPrivilegeMultiplayerSessions, &granted), kErrorNotSignedIn);
		CHECK(!granted);

		// NAME: a rename from Settings is the sign-in's name from then on; the XUID stays.
		peer.context.SetName("Renamed");
		CHECK_EQ(api::XUserGetName(0, name, sizeof name), DWORD{ERROR_SUCCESS});
		CHECK_EQ(std::string(name), std::string("Renamed"));
		CHECK_EQ(api::XUserGetSigninInfo(0, kSigninInfoOnlineXuidOnly, &info), DWORD{ERROR_SUCCESS});
		CHECK_EQ(std::string(info.szUserName), std::string("Renamed"));
		CHECK_EQ(info.xuid, 0x00090000E2E00001ull);
		return 0;
	});
	// 100 polls, one line per user: the log stays readable (I10's XD check waits on this line).
	CHECK_EQ(peer.CountLines("XUserGetSigninState 0 -> 2"), size_t{1});
	CHECK_EQ(peer.CountLines("XUserGetSigninState 1 -> 0"), size_t{1});
}

} // namespace

int main() {
	HashIsFnv1a64();
	XuidRulesInOrder();
	NameRules();
	SavedNameRules();
	EnvironmentIsRead();
	SigninAnswersWithTheIdentity();
	std::puts("SfxtXliveIdentity: ok");
	return 0;
}
