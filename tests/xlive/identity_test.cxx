// Identity and sign-in (XLIVE_API §4): the one local user is the same on every PC (a fixed online XUID, the offline XUID
// the saves live under, and the saved player name or "Player": never the Windows user), and the sign-in ordinals
// answer with it: user 0 signed in to LIVE from the first call, users 1..3 not.
#include "Api.hxx"
#include "Context.hxx"
#include "Identity.hxx"
#include "test_support.hxx"

#include <cstring>
#include <string>
#include <vector>

using namespace xlive;

namespace {

void NamesFollowTheRoomsRule() {
	CHECK(DisplayName("  Bob  ") == std::optional<std::string>("Bob"));
	CHECK(DisplayName("A Very Long Gamertag Indeed") == std::optional<std::string>("A Very Long Gam"));
	CHECK_EQ(DisplayName("A Very Long Gamertag Indeed")->size(), kMaxUserName);
	CHECK(DisplayName("tab\there\x01") == std::optional<std::string>("tabhere"));
	CHECK(DisplayName("\xC3\x8Bmber") == std::optional<std::string>("mber"));   // UTF-8 bytes are not ASCII
	CHECK(!DisplayName("   "));
	CHECK(!DisplayName(""));
	CHECK(!DisplayName("\xC3\x8B"));
}

void SavedNameFileRules() {
	CHECK(SavedDisplayName(R"({"version":1,"player":{"displayName":"Sokiee","inputDelay":2}})") == std::optional<std::string>("Sokiee"));
	CHECK(!SavedDisplayName(R"({"version":2,"player":{"displayName":"Sokiee"}})"));   // another build's file
	CHECK(!SavedDisplayName(R"({"player":{"displayName":"Sokiee"}})"));
	CHECK(!SavedDisplayName(R"({"version":1,"player":{"displayName":7}})"));
	CHECK(!SavedDisplayName(R"({"version":1,"player":{}})"));
	CHECK(!SavedDisplayName(R"({"version":1,"player":{"displayName":""}})"));   // names the sidecar does not load
	CHECK(!SavedDisplayName(R"({"version":1,"player":{"displayName":"tab	here"}})"));
	CHECK(!SavedDisplayName(R"({"version":1,"player":{"displayName":"0123456789012345678901234567890123"}})"));
	CHECK(!SavedDisplayName(R"({"version":1,"player":"Sokiee"})"));
	CHECK(!SavedDisplayName("[1,2]"));
	CHECK(!SavedDisplayName("{not json"));
	CHECK(!SavedDisplayName(""));
}

void TheIdentityIsTheSameOnEveryPc() {
	CHECK_EQ(MakeIdentity(std::nullopt).name, std::string("Player"));
	CHECK_EQ(MakeIdentity(std::nullopt).xuid, kLocalXuid);
	CHECK_EQ(MakeIdentity(std::string("Sokiee")).name, std::string("Sokiee"));
	CHECK_EQ(MakeIdentity(std::string("Sokiee")).xuid, kLocalXuid);   // a name never moves the XUID
	CHECK_EQ(MakeIdentity(std::string("\xC3\x8B\xC3\x8B")).name, std::string("Player"));   // nothing printable left
	CHECK_EQ(MakeIdentity(std::string("  Bob  ")).name, std::string("Bob"));

	// The game wants a nonzero online XUID (its DLC loader ends without one) in the online range, apart from the offline
	// XUID the saves live under.
	CHECK(kLocalXuid != 0);
	CHECK_EQ(kLocalXuid >> 48, 0x0009ull);
	CHECK(kLocalXuid != kOfflineXuid);
	CHECK_EQ(kOfflineXuid, 0x1000100010001000ull);
}

void SigninAnswersWithTheIdentity() {
	Context& context = Context::Process();
	std::vector<std::string> lines;
	context.log.SetSink([&](const std::string& line) { lines.push_back(line); });
	context.id = MakeIdentity(std::string("sokiee"));

	for (int frame = 0; frame < 100; ++frame) {
		CHECK_EQ(api::XUserGetSigninState(0), kSigninToLive);
		CHECK_EQ(api::XUserGetSigninState(1), kSigninNotSignedIn);
	}

	XUSER_SIGNIN_INFO info;
	std::memset(&info, 0xCC, sizeof info);
	CHECK_EQ(api::XUserGetSigninInfo(0, kSigninInfoOnlineXuidOnly, &info), DWORD{ERROR_SUCCESS});
	CHECK_EQ(info.xuid, kLocalXuid);
	CHECK_EQ(info.dwInfoFlags, kUserInfoLiveEnabled);   // never the guest bit
	CHECK_EQ(info.UserSigninState, kSigninToLive);
	CHECK_EQ(info.dwGuestNumber, 0u);
	CHECK_EQ(std::string(info.szUserName), std::string("sokiee"));
	CHECK_EQ(api::XUserGetSigninInfo(0, kSigninInfoOfflineXuidOnly, &info), DWORD{ERROR_SUCCESS});
	CHECK_EQ(info.xuid, kOfflineXuid);
	CHECK_EQ(api::XUserGetSigninInfo(0, 0, &info), DWORD{ERROR_SUCCESS});
	CHECK_EQ(info.xuid, kLocalXuid);
	CHECK_EQ(api::XUserGetSigninInfo(1, kSigninInfoOnlineXuidOnly, &info), kErrorNotLoggedOn);
	CHECK_EQ(info.xuid, 0ull);
	CHECK_EQ(api::XUserGetSigninInfo(0, 0, nullptr), DWORD{ERROR_INVALID_PARAMETER});

	XUID xuid = 0;
	CHECK_EQ(api::XUserGetXUID(0, &xuid), DWORD{ERROR_SUCCESS});
	CHECK_EQ(xuid, kLocalXuid);
	CHECK_EQ(api::XUserGetXUID(2, &xuid), kErrorNotLoggedOn);
	CHECK_EQ(xuid, 0ull);

	char name[16];
	CHECK_EQ(api::XUserGetName(0, name, sizeof name), DWORD{ERROR_SUCCESS});
	CHECK_EQ(std::string(name), std::string("sokiee"));
	char shortName[4];
	CHECK_EQ(api::XUserGetName(0, shortName, sizeof shortName), DWORD{ERROR_SUCCESS});
	CHECK_EQ(std::string(shortName), std::string("sok"));
	CHECK_EQ(api::XUserGetName(1, name, sizeof name), kErrorNotLoggedOn);
	CHECK_EQ(name[0], '\0');

	BOOL granted = FALSE;
	for (DWORD privilege : {kPrivilegeMultiplayerSessions, kPrivilegeCommunications, kPrivilegeCommunicationsFriendsOnly}) {
		granted = FALSE;
		CHECK_EQ(api::XUserCheckPrivilege(0, privilege, &granted), DWORD{ERROR_SUCCESS});
		CHECK(granted);
	}
	CHECK_EQ(api::XUserCheckPrivilege(0, 255, &granted), DWORD{ERROR_SUCCESS});
	CHECK(!granted);
	CHECK_EQ(api::XUserCheckPrivilege(1, kPrivilegeMultiplayerSessions, &granted), kErrorNotLoggedOn);
	CHECK(!granted);

	// Presence and properties are accepted for the four local users and nothing else.
	CHECK_EQ(api::XUserSetContext(0, 0x800A, 1), DWORD{ERROR_SUCCESS});
	CHECK_EQ(api::XUserSetContext(kMaxLocalUsers, 0x800A, 1), DWORD{ERROR_INVALID_PARAMETER});
	const DWORD value = 7;
	CHECK_EQ(api::XUserSetProperty(0, 0x10000002, sizeof value, &value), DWORD{ERROR_SUCCESS});
	CHECK_EQ(api::XUserSetProperty(0, 0x10000002, sizeof value, nullptr), DWORD{ERROR_INVALID_PARAMETER});
	CHECK_EQ(api::XUserSetProperty(kMaxLocalUsers, 0x10000002, 0, nullptr), DWORD{ERROR_INVALID_PARAMETER});

	// 100 polls, one line: the log stays readable.
	size_t stateLines = 0;
	for (const std::string& line : lines) stateLines += line.find("XUserGetSigninState 0 -> 2") != std::string::npos;
	CHECK_EQ(stateLines, size_t{1});
	context.log.SetSink(nullptr);
	context.id = Identity{};
}

} // namespace

int main() {
	NamesFollowTheRoomsRule();
	SavedNameFileRules();
	TheIdentityIsTheSameOnEveryPc();
	SigninAnswersWithTheIdentity();
	std::puts("SfxtXliveIdentity: ok");
	return 0;
}
